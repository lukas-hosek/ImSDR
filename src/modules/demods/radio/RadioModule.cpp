// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioModule.hpp"

#include "base/FrequencyText.hpp"
#include "modules/demods/radio/RadioSettingsJson.hpp"

#include <chrono>
#include <format>
#include <optional>

namespace modules
{

constexpr std::chrono::milliseconds kRadioQueueDepth{250};

// Reads as RadioSettings, with only the current mode
struct RadioBookmark
{
	int version = RadioSettings{}.version;
	RadioMode mode = RadioMode::Wfm;
	std::optional<WfmSettings> wfm;
	std::optional<NfmSettings> nfm;
	std::optional<AmSettings> am;
	std::optional<SsbSettings> ssb;
	std::optional<CwSettings> cw;
};

RadioModule::RadioModule(ModuleContext& context, int number)
	: _mixer(context.mixer), _number(number), _defaultRecordingFolder(context.recordingFolder),
	  _output(_mixer.AddInput()), _recording(std::format("radio {} disk", number), context.openRecordingFile),
	  _processor(_output, _recording.Writer()),
	  _thread(_processor, std::format("radio {}", number))
{
	SendControl();
}

RadioModule::~RadioModule() { _mixer.RemoveInput(*_output); }

void RadioModule::SendControl()
{
	_control.recording = _recording.Request();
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

std::string RadioModule::Title() const { return std::format("RADIO {}", _number); }

std::string RadioModule::Label() const
{
	return Settings().label.empty() ? std::format("Radio {}", _number) : Settings().label;
}

std::string RadioModule::SaveState() const { return SettingsToJson(Settings()); }

std::string RadioModule::SaveBookmarkState() const
{
	const RadioSettings& settings = Settings();
	RadioBookmark bookmark{.mode = settings.mode};
	switch (settings.mode)
	{
	case RadioMode::Wfm:
		bookmark.wfm = settings.wfm;
		break;
	case RadioMode::Nfm:
		bookmark.nfm = settings.nfm;
		break;
	case RadioMode::Am:
		bookmark.am = settings.am;
		break;
	case RadioMode::Usb:
	case RadioMode::Lsb:
		bookmark.ssb = settings.ssb;
		break;
	case RadioMode::Cw:
		bookmark.cw = settings.cw;
		break;
	}
	return SettingsToJson(bookmark);
}

std::expected<void, std::string> RadioModule::LoadState(std::string_view json, StateUse use)
{
	std::expected<RadioSettings, std::string> settings = SettingsFromJson<RadioSettings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	if (use == StateUse::Bookmark)
	{
		RadioSettings next = Settings();
		next.mode = settings->mode;
		CopyCurrentMode(*settings, next);
		*settings = next;
	}
	else if (use == StateUse::NewModule)
	{
		const RadioSettings& own = Settings();
		settings->label = own.label;
		settings->volume = own.volume;
		settings->mode = own.mode;
		settings->wfm.common.squelch = own.wfm.common.squelch;
		settings->nfm.common.squelch = own.nfm.common.squelch;
		settings->nfm.toneSquelch = own.nfm.toneSquelch;
		settings->am.common.squelch = own.am.common.squelch;
		settings->ssb.common.squelch = own.ssb.common.squelch;
		settings->cw.common.squelch = own.cw.common.squelch;
	}
	SetSettings(*settings);
	return {};
}

void RadioModule::Update()
{
	_audioLevel = _processor.TakeAudioLevel();
	_status = _processor.LatestStatus();
	if (_recording.Update(_status.recording, _thread.InputRunId(), _thread.IsClosed()))
		SendControl();
	// What the user changes before the file begins still counts
	if (_recording.IsArmed())
		_recording.SetTarget(NextRecording());
}

void RadioModule::SetRecording(bool on)
{
	if (_recording.Set(on, NextRecording()))
		SendControl();
}

RecordingTarget RadioModule::NextRecording() const
{
	return {
		.format = io::FileFormat::Wav,
		.folderPattern = RecordingFolder(),
		.namePattern = Settings().recordingName.empty() ? kDefaultRecordingName : Settings().recordingName,
		.macros = RecordingMacros(),
	};
}

std::vector<RecordingMacro> RadioModule::RecordingMacros() const
{
	std::vector<RecordingMacro> macros = CommonRecordingMacros();
	macros.push_back(MakeRateMacro("sample rate: 48k"));
	macros.push_back(MakeTextMacro("mode", "WFM, NFM, AM, USB, LSB or CW", ModeName(Settings().mode)));
	macros.push_back(MakeTextMacro("label", "the radio's label: " + Label(), Label()));
	return macros;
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
	_recording.Close();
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
