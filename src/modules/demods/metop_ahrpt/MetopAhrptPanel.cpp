// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptPanel.hpp"

#include "modules/panels/RecordingText.hpp"

#include <imgui_bevel/Form.hpp>

namespace modules
{

constexpr const char* kCaduHelp = "The satellite's frames, 1024 bytes each, derandomized and corrected. SatDump makes "
	"the pictures: open the file with its pipeline MetOp AHRPT, as cadu.";
constexpr const char* kAhrptNameFields = "{date}, {time}, {freq} and {label}";

MetopAhrptPanel::MetopAhrptPanel(MetopAhrptModule& module, IPanelHost& host)
	: _module(module), _host(host), _display(host.CreateConstellationView())
{
}

// As long as something is received, the narrow span does no harm that the SNR doesn't show
std::string MetopAhrptPanel::Warning() const
{
	const MetopAhrptStatus& status = _module.Status();
	return status.isRunning && status.isSpanNarrow && !status.readings.hasSignal ? "narrow span" : "";
}

std::string MetopAhrptPanel::Summary() const
{
	const MetopAhrptStatus& status = _module.Status();
	if (!status.isRunning)
		return "";
	return status.readings.hasSignal ? MetopAhrptDisplay::SnrText(status.readings.snr) + " dB" : "searching";
}

std::string MetopAhrptPanel::DescribeRecording(const RecordingStatus& recording) const
{
	if (recording.state == RecordingStatus::State::Armed)
		return _module.Status().isRunning ? "waiting" : "armed";
	// Beside such a long title, there is just enough room for it
	return RecordingTimeText(recording.seconds) + " · " + ShortByteCountText(recording.bytes);
}

void MetopAhrptPanel::DrawBody() { _display.Render(_module.Status(), _module.GetRecordingStatus().state); }

void MetopAhrptPanel::DrawSettings()
{
	MetopAhrptSettings settings = _module.Settings();
	bevel::Form::Section("RECORDING");
	bevel::Form::TextRow("Format", "CADU", kSettingsControlColumn);
	bevel::Form::Info(kCaduHelp);
	_recordingRows.Render(_module, settings.recordingFolder, _module.DefaultRecordingFolder(), settings.recordingName,
		kDefaultMetopAhrptRecordingName, kAhrptNameFields, _host, kSettingsControlColumn);
	bevel::Form::Rule(kSettingsRuleMargin);
	bevel::Form::Section("DECODER");
	bevel::Form::Row("Label", kSettingsControlColumn);
	_labelField.Render(settings.label, _module.Title().c_str());
	_snapRow.Render(settings.snapHz, kSettingsControlColumn);
	if (settings != _module.Settings())
		_module.SetSettings(settings);
}

void RegisterMetopAhrpt(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(MetopAhrptModule::Type());
	panels.Add(MetopAhrptModule::kTypeId, [](IModule& module, IPanelHost& host) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<MetopAhrptPanel>(static_cast<MetopAhrptModule&>(module), host);
	});
}

} // namespace modules
