// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptModule.hpp"

#include "base/FrequencyText.hpp"
#include "modules/SettingsJson.hpp"
#include "modules/SnapSteps.hpp"

#include <chrono>
#include <format>

namespace modules
{

constexpr std::chrono::milliseconds kMetopAhrptQueueDepth{250};

MetopAhrptModule::MetopAhrptModule(ModuleContext& context, int number)
	: _number(number), _defaultRecordingFolder(context.recordingFolder),
	  _recording(std::format("ahrpt {} disk", number), context.openRecordingFile), _processor(_recording.Writer()),
	  _thread(_processor, std::format("ahrpt {}", number))
{
	SendControl();
}

void MetopAhrptModule::SendControl()
{
	_control.recording = _recording.Request();
	_processor.SetControl(_control);
	_thread.Wake();
}

void MetopAhrptModule::SetSettings(const MetopAhrptSettings& settings)
{
	_settings = settings;
	_settings.snapHz = LimitSnapStep(settings.snapHz, MetopAhrptSettings().snapHz);
}

std::string MetopAhrptModule::Label() const
{
	return _settings.label.empty() ? Title() : _settings.label;
}

std::string MetopAhrptModule::Title() const
{
	return _number == 1 ? kMetopAhrptName : std::format("{} {}", kMetopAhrptName, _number);
}

void MetopAhrptModule::Update()
{
	_status = _processor.LatestStatus();
	if (_recording.Update(_status.recording, _thread.InputRunId(), _thread.IsClosed()))
		SendControl();
	// What the user changes before the file begins still counts
	if (_recording.IsArmed())
		_recording.SetTarget(NextRecording());
}

std::string MetopAhrptModule::SaveState() const { return SettingsToJson(_settings); }

// Reads as MetopAhrptSettings
struct MetopAhrptBookmark
{
	int version = MetopAhrptSettings{}.version;
	double snapHz = 0;
};

std::string MetopAhrptModule::SaveBookmarkState() const
{
	return SettingsToJson(MetopAhrptBookmark{.snapHz = _settings.snapHz});
}

std::expected<void, std::string> MetopAhrptModule::LoadState(std::string_view json, StateUse use)
{
	const std::expected<MetopAhrptSettings, std::string> settings = SettingsFromJson<MetopAhrptSettings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	MetopAhrptSettings next = *settings;
	if (use == StateUse::Bookmark)
	{
		next = _settings;
		next.snapHz = settings->snapHz;
	}
	else if (use == StateUse::NewModule)
		next.label = _settings.label;
	SetSettings(next);
	return {};
}

std::string MetopAhrptModule::ProposeBookmarkName() const
{
	return std::format("{} {}", base::MegahertzText(_control.frequency), kMetopAhrptName);
}

dsp::QueueHealth MetopAhrptModule::Health() const
{
	return _thread.Health().CombinedWith(_status.decoding).CombinedWith(_recording.Health());
}

void MetopAhrptModule::Close()
{
	_thread.Close();
	_recording.Close();
}

void MetopAhrptModule::SetInput(dsp::BlockStream* dspStream)
{
	_input = dspStream;
	_thread.SetInput(dspStream, kMetopAhrptQueueDepth);
}

Band MetopAhrptModule::GetBand() const
{
	return {_control.frequency, -kMetopAhrptReach, kMetopAhrptReach, kMetopAhrptNeededReach};
}

void MetopAhrptModule::SetCenter(double hz, const dsp::Converter& converter)
{
	if (!CanTune() || (hz == _control.frequency && converter == _control.converter))
		return;
	_control.frequency = hz;
	_control.converter = converter;
	SendControl();
}

void MetopAhrptModule::SetRecording(bool on)
{
	if (_recording.Set(on, NextRecording()))
		SendControl();
}

std::filesystem::path MetopAhrptModule::RecordingFolder() const
{
	return _settings.recordingFolder.empty() ? _defaultRecordingFolder : _settings.recordingFolder;
}

void MetopAhrptModule::SetRecordingFolder(const std::filesystem::path& folder) { _settings.recordingFolder = folder; }

std::vector<RecordingMacro> MetopAhrptModule::RecordingMacros() const
{
	std::vector<RecordingMacro> macros = CommonRecordingMacros();
	macros.push_back(MakeTextMacro("label", "the decoder's label: " + Label(), Label()));
	return macros;
}

bool MetopAhrptModule::NeedsSdrLock() const
{
	return _recording.Request().on && _input != nullptr && _input->IsRunning();
}

RecordingTarget MetopAhrptModule::NextRecording() const
{
	return {
		.format = io::FileFormat::Cadu,
		.folderPattern = RecordingFolder(),
		.namePattern = _settings.recordingName.empty() ? kDefaultMetopAhrptRecordingName : _settings.recordingName,
		.macros = RecordingMacros(),
	};
}

} // namespace modules
