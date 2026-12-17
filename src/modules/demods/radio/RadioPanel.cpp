// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioPanel.hpp"

#include "modules/panels/LevelScale.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>

namespace modules
{

constexpr float kRadioSettingsControlColumn = 110.0f; // at 1x scale
constexpr int kVolumeSteps = 100;
constexpr float kAudioMeterRange = 50.0f; // dB

constexpr const char* kWfmDeEmphasisHelp = "Broadcast FM standard: 50 µs in Europe and most of the world, 75 µs in the "
	"Americas and South Korea.";

static std::vector<bevel::KeySpec> MakeFilterKeys()
{
	std::vector<bevel::KeySpec> keys;
	for (const double width : kWfmFilterWidths)
		keys.push_back({std::format("{:g}k", width / 1e3)});
	return keys;
}

static std::vector<bevel::KeySpec> MakeDeEmphasisKeys()
{
	std::vector<bevel::KeySpec> keys;
	for (const double timeConstant : kWfmDeEmphases)
		keys.push_back({timeConstant > 0 ? std::format("{:g} µs", timeConstant) : "Off"});
	return keys;
}

// A row with one key for each of the values that a setting can have
static void ChoiceRow(const char* label, bevel::KeyGroup& keys, std::span<const double> values, double& value,
	float controlColumn)
{
	const auto current = std::ranges::find(values, value);
	const int picked = bevel::Form::KeyRow(label, keys, 1u << (current - values.begin()), controlColumn);
	if (picked >= 0)
		value = values[static_cast<size_t>(picked)];
}

RadioPanel::RadioPanel(RadioModule& radio)
	: _radio(radio), _filterKeys("filter", MakeFilterKeys()), _deEmphasisKeys("de-emphasis", MakeDeEmphasisKeys())
{
}

std::string RadioPanel::Title() const { return std::format("RADIO {}", _radio.Number()); }

std::string RadioPanel::Summary() const
{
	const std::string summary = std::format("{:.3f} WFM", _radio.GetBand().center / 1e6);
	return _radio.IsSpanTooNarrow() ? summary + " · span too narrow" : summary;
}

void RadioPanel::DrawBody()
{
	RadioSettings settings = _radio.Settings();
	ChoiceRow("Filter", _filterKeys, kWfmFilterWidths, settings.wfm.filterWidth, kPanelControlColumn);
	DrawVolume(settings);
	DrawAudioLevel();
	if (_radio.IsSpanTooNarrow())
		bevel::Form::Caption("Silent: the filter is wider than the span");
	if (settings != _radio.Settings())
		_radio.SetSettings(settings);
}

void RadioPanel::DrawVolume(RadioSettings& settings)
{
	bevel::Form::Row("Volume", kPanelControlColumn);
	int step = static_cast<int>(std::lround(settings.volume * kVolumeSteps));
	if (_volumeSlider.Render(step, kVolumeSteps + 1, step > 0 ? std::format("{} %", step) : "muted"))
		settings.volume = static_cast<float>(step) / kVolumeSteps;
}

void RadioPanel::DrawAudioLevel()
{
	const dsp::SignalLevel& level = _radio.AudioLevel();
	const float gain = RadioGain(_radio.Settings());
	bevel::Form::Row("Audio", kPanelControlColumn);
	_audioMeter.Render(ToMeter(gain * std::sqrt(level.power), kAudioMeterRange),
		ToMeter(gain * level.peak, kAudioMeterRange));
}

void RadioPanel::DrawSettings()
{
	RadioSettings settings = _radio.Settings();
	bevel::Form::Section("WFM");
	ChoiceRow("De-emphasis", _deEmphasisKeys, kWfmDeEmphases, settings.wfm.deEmphasis, kRadioSettingsControlColumn);
	bevel::Form::Info(kWfmDeEmphasisHelp);
	bevel::Form::Rule();
	if (bevel::Form::ButtonRow("Kept per mode", _resetButton))
		settings.wfm = {};
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("All settings of WFM back to their defaults");
	if (settings != _radio.Settings())
		_radio.SetSettings(settings);
}

void RegisterRadio(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(RadioModule::Type());
	panels.Add(RadioModule::kTypeId, [](IModule& module) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<RadioPanel>(static_cast<RadioModule&>(module));
	});
}

} // namespace modules
