// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/recorder/BasebandRecorder.hpp"

#include "base/FrequencyText.hpp"
#include "modules/SettingsJson.hpp"

#include <chrono>
#include <format>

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
	: _defaultRecordingFolder(context.recordingFolder),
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

void BasebandRecorder::SetSettings(const BasebandSettings& settings)
{
	_settings = settings;
	SendControl();
}

dsp::StreamInfo BasebandRecorder::Stream() const
{
	return _source != nullptr ? _source->RecordStreamInfo() : dsp::StreamInfo{};
}

void BasebandRecorder::Update()
{
	static_cast<void>(_recording.Update(_processor.LatestProgress(), _thread.IsClosed()));
	FollowRec();
	// What the user changes before the file begins still goes into it
	if (_recording.IsArmed())
		_recording.SetTarget(Target());
}

std::string BasebandRecorder::SaveState() const { return SettingsToJson(_settings); }

std::expected<void, std::string> BasebandRecorder::LoadState(std::string_view json, StateUse use)
{
	const std::expected<BasebandSettings, std::string> settings = SettingsFromJson<BasebandSettings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	// A bookmark of the whole span only tunes the SDR, which the engine does
	if (use == StateUse::Session)
		SetSettings(*settings);
	return {};
}

std::string BasebandRecorder::ProposeBookmarkName() const
{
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

RecordingTarget BasebandRecorder::Target() const
{
	std::string description = _source != nullptr ? _source->DescribeHardware() : std::string();
	if (const int decimation = Stream().decimation; decimation > 1)
		description += std::format("; decimated by {}", decimation);
	return {
		.format = io::FileFormat::SigMf,
		.folder = RecordingFolder(),
		.namePattern = _settings.recordingName,
		.label = Label(),
		.description = std::move(description),
	};
}

void BasebandRecorder::SendControl()
{
	RecordingRequest request = _recording.Request();
	request.on &= _isConnected;
	_processor.SetControl({.format = _settings.format, .recording = request});
	_thread.Wake();
}

void BasebandRecorder::FollowRec()
{
	const bool shouldBeConnected = _recording.Request().on && _source != nullptr;
	if (_isConnected && !shouldBeConnected)
	{
		Disconnect();
		SendControl();
	}
	// Right after a release, the processor may still have blocks of the last recording. A new one that began with those
	// would also end with them.
	else if (!_isConnected && shouldBeConnected && !_thread.IsChangingInput())
	{
		_isConnected = true;
		SendControl();
		_thread.SetInput(&_source->RecordStream(), kRecorderQueueDepth);
	}
}

void BasebandRecorder::Disconnect()
{
	if (!_isConnected)
		return;
	_thread.SetInput(nullptr, kRecorderQueueDepth);
	_isConnected = false;
}

} // namespace modules
