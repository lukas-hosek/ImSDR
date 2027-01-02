// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/recorder/BasebandRecorder.hpp"

#include "base/FrequencyText.hpp"
#include "modules/IqCorrections.hpp"
#include "modules/SettingsJson.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>

template <>
struct glz::meta<modules::BasebandCapture>
{
	using enum modules::BasebandCapture;
	static constexpr auto value = glz::enumerate("full", Full, "slice", Slice);
};

template <>
struct glz::meta<modules::BasebandFormat>
{
	using enum modules::BasebandFormat;
	static constexpr auto value = glz::enumerate("native", Native, "ci16", Ci16, "cf32", Cf32);
};

namespace modules
{

constexpr std::chrono::milliseconds kRecorderQueueDepth{250};
// A fast SDR fills a block of 1 MB every few milliseconds
constexpr size_t kPermanentBasebandBytes = size_t{8} << 20;

BasebandRecorder::BasebandRecorder(const ModuleContext& context)
	: _defaultRecordingFolder(context.basebandFolder),
	  _recording("baseband disk", context.openRecordingFile, kPermanentBasebandBytes),
	  _processor(_recording.Writer()), _thread(_processor, "baseband")
{
	SendControl();
}

void BasebandRecorder::SetInput(IIqSource* source)
{
	// Nothing has been recorded yet, so there is nothing to finish either. Otherwise the blocks that are still queued
	// go into the file, and its end releases REC.
	if (_recording.IsArmed())
		SetRecording(false);
	Disconnect();
	_source = source;
}

bool BasebandRecorder::NeedsSdrLock() const
{
	if (_source == nullptr || !_recording.Request().on)
		return false;
	const SourceState state = _source->GetStatus().state;
	return state == SourceState::Starting || state == SourceState::Running;
}

void BasebandRecorder::SetSettings(const BasebandSettings& settings)
{
	BasebandSettings next = settings;
	next.sliceWidth = *std::ranges::min_element(kSliceWidths, {},
		[wanted = int64_t{settings.sliceWidth}](int width) { return std::abs(width - wanted); });
	if (NeedsSdrLock())
	{
		next.capture = _settings.capture;
		next.sliceWidth = _settings.sliceWidth;
		next.format = _settings.format;
	}
	_settings = next;
	SendControl();
}

dsp::StreamInfo BasebandRecorder::Stream() const
{
	const dsp::StreamInfo span = _source != nullptr ? _source->RecordStreamInfo() : dsp::StreamInfo{};
	return IsSlice() && span.sampleRate > 0 ? SliceStream(span, _settings.sliceWidth) : span;
}

bool BasebandRecorder::IsAsReceived() const { return modules::IsAsReceived(_settings.capture, Stream()); }

bool BasebandRecorder::IsSliceTooWide() const
{
	return IsSlice() && Stream().sampleRate > 0 && _settings.sliceWidth > _source->SampleRate();
}

Band BasebandRecorder::GetBand() const
{
	const double halfWidth = _settings.sliceWidth / 2.0;
	return {_sliceCenter, -halfWidth, halfWidth};
}

void BasebandRecorder::SetCenter(double hz, const dsp::Converter& converter)
{
	if (!CanTune() || (hz == _sliceCenter && converter == _converter))
		return;
	_sliceCenter = hz;
	_converter = converter;
	SendControl();
}

void BasebandRecorder::Update()
{
	if (const uint32_t runId = _source != nullptr ? _source->RecordStream().RunId() : 0; runId != _runId)
	{
		_runId = runId;
		_earlierLosses = {};
	}
	static_cast<void>(_recording.Update(_processor.LatestProgress(), _runId, _thread.IsClosed()));
	// The span may have become narrower than the slice since REC was pressed
	if (_recording.IsArmed() && !CanRecord())
		SetRecording(false);
	FollowRec();
	// What the user changes before the file begins still goes into it
	if (_recording.IsArmed())
		_recording.SetTarget(Target());
}

dsp::QueueHealth BasebandRecorder::Health() const
{
	return _earlierLosses.CombinedWith(_thread.Health()).CombinedWith(_recording.Health());
}

std::string BasebandRecorder::SaveState() const { return SettingsToJson(_settings); }

// Reads as BasebandSettings
struct BasebandBookmark
{
	int version = BasebandSettings{}.version;
	BasebandCapture capture = BasebandCapture::Full;
	int sliceWidth = 0;
};

std::string BasebandRecorder::SaveBookmarkState() const
{
	return SettingsToJson(BasebandBookmark{.capture = _settings.capture, .sliceWidth = _settings.sliceWidth});
}

std::expected<void, std::string> BasebandRecorder::LoadState(std::string_view json, StateUse use)
{
	const std::expected<BasebandSettings, std::string> settings = SettingsFromJson<BasebandSettings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	if (NeedsSdrLock())
		return std::unexpected("A recording is running");
	if (use == StateUse::Session)
		SetSettings(*settings);
	// A bookmark of the whole span only tunes the SDR, which the engine does
	else if (settings->capture == BasebandCapture::Slice)
	{
		BasebandSettings next = _settings;
		next.capture = BasebandCapture::Slice;
		next.sliceWidth = settings->sliceWidth;
		SetSettings(next);
	}
	return {};
}

std::string BasebandRecorder::ProposeBookmarkName() const
{
	if (IsSlice())
		return std::format("{} {}", base::MegahertzText(_sliceCenter), ShortLabel());
	return std::format("{} {}", base::MegahertzText(_source != nullptr ? _source->CenterFrequency() : 0), Label());
}

void BasebandRecorder::Close()
{
	Disconnect();
	_recording.Close();
	_thread.Close();
}

void BasebandRecorder::SetRecording(bool on)
{
	if (_recording.Set(on, Target()))
		FollowRec();
}

std::filesystem::path BasebandRecorder::RecordingFolder() const
{
	return _settings.recordingFolder.empty() ? _defaultRecordingFolder : _settings.recordingFolder;
}

void BasebandRecorder::SetRecordingFolder(const std::filesystem::path& folder)
{
	BasebandSettings settings = _settings;
	settings.recordingFolder = folder;
	SetSettings(settings);
}

std::vector<RecordingMacro> BasebandRecorder::RecordingMacros() const
{
	std::vector<RecordingMacro> macros = CommonRecordingMacros();
	macros.push_back(MakeRateMacro("sample rate: 8M"));
	macros.push_back({"format", "of the samples: ci8",
		[](const RecordingStart& start) { return std::string(dsp::NameOf(start.format)); }});
	return macros;
}

RecordingTarget BasebandRecorder::Target() const
{
	std::string description = _source != nullptr ?
		_source->DescribeHardware(IsSlice() ? IqStreamKind::Dsp : IqStreamKind::Record) : std::string();
	if (const int decimation = Stream().decimation; decimation > 1)
		description += std::format("; decimated by {}", decimation);
	if (IsSlice() && _source != nullptr)
		description += std::format("; {} {}", kSliceDescription, base::MegahertzText(_source->SampleRate()));
	return {
		.format = io::FileFormat::SigMf,
		.folderPattern = RecordingFolder(),
		.namePattern = _settings.recordingName.empty() ? std::string(kDefaultBasebandName) : _settings.recordingName,
		.macros = RecordingMacros(),
		.description = std::move(description),
	};
}

void BasebandRecorder::SendControl()
{
	RecordingRequest request = _recording.Request();
	// Only for what has no file yet. One that is open gets all blocks that are still queued, and then ends by itself.
	if (_recording.IsArmed() && _input == nullptr)
		request.on = false;
	_processor.SetControl({
		.capture = _settings.capture,
		.sliceWidth = _settings.sliceWidth,
		.sliceCenter = _sliceCenter,
		.converter = _converter,
		.format = _settings.format,
		.recording = request,
	});
	_thread.Wake();
}

dsp::BlockStream* BasebandRecorder::WantedInput() const
{
	// The thread doesn't read any more once it is closed, and a stream waits until its blocks are read
	if (!_recording.Request().on || _recording.IsClosing() || _source == nullptr)
		return nullptr;
	return IsSlice() ? &_source->DspStream() : &_source->RecordStream();
}

void BasebandRecorder::FollowRec()
{
	dsp::BlockStream* const wanted = WantedInput();
	if (_input != nullptr && _input != wanted)
	{
		Disconnect();
		// For the other stream, if the user has switched between the span and the slice
		_recording.PressAgain();
		SendControl();
	}
	// Right after a release, the processor may still have blocks of the last recording. A new one that began with those
	// would also end with them.
	if (_input == nullptr && wanted != nullptr && !_thread.IsChangingInput())
	{
		_input = wanted;
		SendControl();
		_thread.SetInput(_input, kRecorderQueueDepth);
	}
}

void BasebandRecorder::Disconnect()
{
	if (_input == nullptr)
		return;
	// The thread's next input counts from zero
	_earlierLosses = _earlierLosses.CombinedWith(_thread.Health());
	_earlierLosses.fill = 0;
	_thread.SetInput(nullptr, kRecorderQueueDepth);
	_input = nullptr;
}

} // namespace modules
