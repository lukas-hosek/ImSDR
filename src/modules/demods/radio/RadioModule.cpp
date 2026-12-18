// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioModule.hpp"

#include "base/FrequencyText.hpp"
#include "modules/demods/radio/RadioSettingsJson.hpp"

#include <chrono>
#include <format>

namespace modules
{

constexpr std::chrono::milliseconds kRadioQueueDepth{250};

RadioModule::RadioModule(ModuleContext& context, int number)
	: _mixer(context.mixer), _number(number), _defaultRecordingFolder(context.recordingFolder),
	  _output(_mixer.AddInput()), _recording(std::format("radio {} disk", number), context.openRecordingFile), _processor(_output, _recording),
	  _thread(_processor, std::format("radio {}", number))
{
	SendControl();
}

RadioModule::~RadioModule() { _mixer.RemoveInput(*_output); }

void RadioModule::SendControl()
{
	_processor.SetControl(_control);
	_thread.Wake();
}

void RadioModule::SetSettings(const RadioSettings& settings)
{
	_control.settings = LimitRadioSettings(settings);
	SendControl();
}

bool RadioModule::IsSpanTooNarrow() const
{
	const double spanWidth = _processor.SpanWidth();
	return spanWidth > 0 && GetBand().Width() > spanWidth;
}

std::string RadioModule::Label() const
{
	return Settings().label.empty() ? std::format("Radio {}", _number) : Settings().label;
}

std::string RadioModule::SaveState() const { return SettingsToJson(Settings()); }

std::expected<void, std::string> RadioModule::LoadState(std::string_view json, StateUse use)
{
	std::expected<RadioSettings, std::string> settings = SettingsFromJson<RadioSettings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	if (use == StateUse::Bookmark)
	{
		settings->label = Settings().label;
		settings->volume = Settings().volume;
		settings->recordingFolder = Settings().recordingFolder;
		settings->recordingName = Settings().recordingName;
		settings->recordOnlyWhenOpen = Settings().recordOnlyWhenOpen;
	}
	SetSettings(*settings);
	return {};
}

void RadioModule::Update()
{
	_audioLevel = _processor.TakeAudioLevel();
	_status = _processor.LatestStatus();
	_recording.Update();
	// A recording that ended by itself releases REC. Only that of this press: an older one can't cancel it.
	const RecordingRequest& request = _control.recording;
	const bool isFileOfThisPress = _status.recordingRequestId == request.id;
	if (request.on && isFileOfThisPress &&
		(_status.isRecordingOver || _recording.Status().state == RecordingStatus::State::Failed))
		SetRecording(false);
	// The writer's last call from the processing thread has been made
	if (_isClosing && _thread.IsClosed() && !_recording.IsClosed())
		_recording.Close();
}

void RadioModule::SetRecording(bool on)
{
	if (on == _control.recording.on)
		return;
	if (on)
	{
		_recording.SetTarget({
			.format = io::FileFormat::Wav,
			.folder = RecordingFolder(),
			.namePattern = Settings().recordingName,
			.label = Label(),
		});
		_control.recording = {.id = _control.recording.id + 1, .on = true};
	}
	else
		_control.recording.on = false;
	SendControl();
}

RecordingStatus RadioModule::GetRecordingStatus() const
{
	const RecordingRequest& request = _control.recording;
	RecordingStatus status;
	// Until its file begins, the writer's state belongs to an earlier press
	if (_status.recordingRequestId == request.id)
		status = _recording.Status();
	else if (request.on)
		status.state = RecordingStatus::State::Armed;
	status.requestId = request.id;
	return status;
}

std::filesystem::path RadioModule::RecordingFolder() const
{
	return Settings().recordingFolder.empty() ? _defaultRecordingFolder : Settings().recordingFolder;
}

void RadioModule::SetRecordingFolder(const std::filesystem::path& folder)
{
	RadioSettings settings = Settings();
	settings.recordingFolder = folder;
	SetSettings(settings);
}

static std::string RdsTextWithoutEnd(std::span<const uint8_t> characters)
{
	std::string text = dsp::RdsToUtf8(characters);
	text.erase(text.find_last_not_of(' ') + 1);
	return text;
}

std::string RadioModule::StationName() const
{
	return _status.rds.hasStationName ? RdsTextWithoutEnd(_status.rds.stationName) : "";
}

std::string RadioModule::RadioText() const
{
	const dsp::RdsText& rds = _status.rds;
	return rds.hasRadioText ? RdsTextWithoutEnd(std::span(rds.radioText).first(rds.radioTextLength)) : "";
}

// The name that the station sends, if it does
std::string RadioModule::ProposeBookmarkName() const
{
	const std::string stationName = StationName();
	if (!stationName.empty())
		return stationName;
	return std::format("{} {}", base::MegahertzText(_control.frequency), ModeName(Settings().mode));
}

void RadioModule::Close()
{
	// So that the rest of the audio fades out before the radio is removed from the mix. The thread may still apply
	// settings, but they no longer change the gain.
	_output->FadeOut();
	_thread.Close();
	// Update() closes the writer once the thread has ended
	_isClosing = true;
}

void RadioModule::SetInput(dsp::BlockStream* dspStream) { _thread.SetInput(dspStream, kRadioQueueDepth); }

Band RadioModule::GetBand() const
{
	const FilterEdges edges = GetFilterEdges(Settings());
	return {_control.frequency, edges.low, edges.high};
}

void RadioModule::SetEdge(BandEdge edge, double offset)
{
	RadioSettings settings = Settings();
	SetBandEdge(settings, edge, offset);
	if (settings != Settings())
		SetSettings(settings);
}

void RadioModule::SetCenter(double hz, const dsp::Converter& converter)
{
	if (hz == _control.frequency && converter == _control.converter)
		return;
	_control.frequency = hz;
	_control.converter = converter;
	SendControl();
}

} // namespace modules
