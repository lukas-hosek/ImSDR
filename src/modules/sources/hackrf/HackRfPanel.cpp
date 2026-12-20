// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfPanel.hpp"

#include "base/FrequencyText.hpp"
#include "modules/panels/RecordingText.hpp"
#include "modules/panels/SdrText.hpp"
#include "modules/sources/hackrf/HackRfLibrary.hpp"

#include <algorithm>
#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace modules
{

// At 1x scale, above and below the rule in the window, on top of the form's spacing
constexpr float kBodyRuleMargin = 3.0f;

constexpr const char* kAutomaticFilter = "Auto · ¾ of rate";

// In the order of their keys
enum HackRfSwitch
{
	kPreampSwitch,
	kBiasTeeSwitch
};

HackRfPanel::HackRfPanel(HackRfSource& source)
	: _source(source), _switches("switches", {{"Preamp"}, {"Bias-T"}})
{
	_filterOptions.push_back({.label = kAutomaticFilter});
	for (const double width : kHackRfFilterWidths)
		_filterOptions.push_back({.label = base::MegahertzText(width)});
}

std::string HackRfPanel::Summary() const
{
	const HackRfSettings& settings = _source.Settings();
	return std::format("LNA {} · VGA {} · {:g} MS/s", settings.lnaGain, settings.vgaGain, settings.sampleRate / 1e6);
}

void HackRfPanel::DrawBody()
{
	HackRfSettings settings = _source.Settings();
	DrawGains(settings);
	DrawSwitches(settings);
	_correctionKeys.Render(settings.corrections);
	_adcMeter.Render(_source.AdcLevel());
	bevel::Form::Rule(kBodyRuleMargin);
	DrawSampleRate(settings);
	DrawFilter(settings);
	_decimationKeys.Render(settings.decimation, IsLocked());
	bevel::Form::Caption(SpanText(settings.sampleRate, settings.decimation).c_str());
	if (IsLocked())
		bevel::Form::LockNote(LockText(_source.LockHolder()).c_str());
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void HackRfPanel::DrawGains(HackRfSettings& settings)
{
	const auto drawGain = [](const char* label, bevel::StopSlider& slider, int& gain, int highest, int step)
	{
		bevel::Form::Row(label, kPanelControlColumn);
		int stop = gain / step;
		if (slider.Render(stop, highest / step + 1, std::format("{} dB", gain)))
			gain = stop * step;
	};
	drawGain("LNA", _lnaSlider, settings.lnaGain, kHackRfMaxLnaGain, kHackRfLnaGainStep);
	drawGain("VGA", _vgaSlider, settings.vgaGain, kHackRfMaxVgaGain, kHackRfVgaGainStep);
}

void HackRfPanel::DrawSwitches(HackRfSettings& settings)
{
	const uint32_t onMask =
		(settings.preamp ? 1u << kPreampSwitch : 0u) | (settings.biasTee ? 1u << kBiasTeeSwitch : 0u);
	switch (bevel::Form::KeyRow("RF", _switches, onMask, kPanelControlColumn))
	{
	case kPreampSwitch: settings.preamp = !settings.preamp; break;
	case kBiasTeeSwitch: settings.biasTee = !settings.biasTee; break;
	default: break;
	}
	if (_switches.HoveredKey() == kBiasTeeSwitch)
		bevel::Tooltip("Puts 3.3 V on the antenna port");
}

void HackRfPanel::DrawSampleRate(HackRfSettings& settings)
{
	bevel::Form::Row("Rate", kPanelControlColumn);
	const bevel::GreyedOut greyedOut(IsLocked());
	const auto current = std::ranges::find(kHackRfSampleRates, settings.sampleRate);
	int stop = static_cast<int>(current - kHackRfSampleRates.begin());
	if (_rateSlider.Render(stop, static_cast<int>(kHackRfSampleRates.size()),
			std::format("{:g} MS/s", settings.sampleRate / 1e6)))
		settings.sampleRate = kHackRfSampleRates[static_cast<size_t>(stop)];
}

void HackRfPanel::DrawFilter(HackRfSettings& settings)
{
	bevel::Form::Row("Filter", kPanelControlColumn);
	const bevel::GreyedOut greyedOut(IsLocked());
	HackRfSettings automatic = settings;
	automatic.filterWidth = 0;
	_filterOptions.front().note = base::MegahertzText(HackRfFilterWidth(automatic));

	// 0, so the automatic one, isn't found
	const auto current = std::ranges::find(kHackRfFilterWidths, settings.filterWidth);
	const bool isAutomatic = current == kHackRfFilterWidths.end();
	const size_t selected = isAutomatic ? 0 : static_cast<size_t>(current - kHackRfFilterWidths.begin()) + 1;
	const int picked = _filterList.Render(_filterOptions[selected].label, static_cast<int>(selected), _filterOptions);
	if (picked >= 0)
		settings.filterWidth = picked == 0 ? 0 : kHackRfFilterWidths[static_cast<size_t>(picked) - 1];
}

void HackRfPanel::DrawSettings()
{
	HackRfSettings settings = _source.Settings();
	bevel::Form::Section("DEVICE");
	bevel::Form::TextRow("Serial", ShortSerialText(_source.SerialNumber()).c_str(), kSettingsControlColumn);
	// The HackRF changes to an external clock by itself
	bevel::Form::TextRow("Clock", _source.Report().hasExternalClock ? "CLKIN" : "Internal", kSettingsControlColumn);
	bevel::Form::Row("PPM", kSettingsControlColumn);
	{
		const bevel::GreyedOut greyedOut(IsLocked());
		_ppmField.Render(settings.ppm, -kHackRfMaxPpm, kHackRfMaxPpm);
	}
	bevel::Form::Rule(kSettingsRuleMargin);

	const std::string firmware(_source.Report().firmware.View());
	if (bevel::Form::ButtonRow(firmware.empty() ? "" : ("fw " + firmware).c_str(), _resetButton, IsLocked()))
		settings = {};
	if (ImGui::IsItemHovered())
		bevel::Tooltip("All settings of this HackRF back to their defaults");
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void RegisterHackRf(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(std::make_unique<HackRfProvider>(std::make_unique<HackRfLibrary>()));
	panels.Add(HackRfSource::kTypeId, [](IModule& module, IPanelHost&) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<HackRfPanel>(static_cast<HackRfSource&>(module));
	});
}

} // namespace modules
