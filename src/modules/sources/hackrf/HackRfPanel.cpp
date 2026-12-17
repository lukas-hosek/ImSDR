// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfPanel.hpp"

#include "modules/sources/hackrf/HackRfLibrary.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>

namespace modules
{

constexpr float kSettingsControlColumn = 110.0f; // at 1x scale
constexpr size_t kShownSerialLength = 12;

// The meter of the analog-to-digital converter shows this many dB below its full scale. The last ones are too much
// for a signal that may still get stronger.
constexpr float kAdcMeterRange = 50.0f;
constexpr float kAdcHeadroom = 6.0f;
// The converter has no value for the full scale itself
constexpr float kHighestAdcValue = 127.0f / 128.0f;

constexpr const char* kAutomaticFilter = "Auto · ¾ of rate";

// In the order of their keys
enum HackRfSwitch
{
	kPreampSwitch,
	kBiasTeeSwitch,
	kDcBlockSwitch
};

static std::string FormatMegahertz(double hz) { return std::format("{:g} MHz", hz / 1e6); }

// "Span 500 kHz · 500 kS/s to the DSP"
static std::string DescribeSpan(const HackRfSettings& settings)
{
	const double span = settings.sampleRate / settings.decimation;
	const std::string text = span < 1e6 ? std::format("Span {:g} kHz", span / 1e3) : "Span " + FormatMegahertz(span);
	if (settings.decimation == 1)
		return text + ", no decimation";
	return std::format("{} · {:g} kS/s to the DSP", text, span / 1e3);
}

// From a level where 1 is the full scale to a part of the meter's width
static float ToAdcMeter(float amplitude)
{
	return amplitude > 0 ? std::max(0.0f, 1 + 20 * std::log10(amplitude / kHighestAdcValue) / kAdcMeterRange) : 0;
}

HackRfPanel::HackRfPanel(HackRfSource& source)
	: _source(source), _switches("switches", {{"Preamp"}, {"Bias-T"}, {"DC block"}}),
	  _adcMeter(kAdcHeadroom / kAdcMeterRange)
{
	_filterOptions.push_back({.label = kAutomaticFilter});
	for (const double width : kHackRfFilterWidths)
		_filterOptions.push_back({.label = FormatMegahertz(width)});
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
	DrawAdcLevel();
	bevel::Form::Rule();
	DrawSampleRate(settings);
	DrawFilter(settings);
	_decimationKeys.Render(settings.decimation);
	bevel::Form::Caption(DescribeSpan(settings).c_str());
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
	const uint32_t onMask = (settings.preamp ? 1u << kPreampSwitch : 0u) |
		(settings.biasTee ? 1u << kBiasTeeSwitch : 0u) | (settings.dcBlock ? 1u << kDcBlockSwitch : 0u);
	switch (bevel::Form::KeyRow("RF", _switches, onMask, kPanelControlColumn))
	{
	case kPreampSwitch: settings.preamp = !settings.preamp; break;
	case kBiasTeeSwitch: settings.biasTee = !settings.biasTee; break;
	case kDcBlockSwitch: settings.dcBlock = !settings.dcBlock; break;
	default: break;
	}
	if (_switches.HoveredKey() == kBiasTeeSwitch)
		ImGui::SetTooltip("Puts 3.3 V on the antenna port");
	else if (_switches.HoveredKey() == kDcBlockSwitch)
		ImGui::SetTooltip("Removes the DC spike at the centre");
}

void HackRfPanel::DrawAdcLevel()
{
	const dsp::SignalLevel& level = _source.AdcLevel();
	bevel::Form::Row("ADC", kPanelControlColumn);
	_adcMeter.Render(ToAdcMeter(std::sqrt(level.power)), ToAdcMeter(level.peak));
}

void HackRfPanel::DrawSampleRate(HackRfSettings& settings)
{
	bevel::Form::Row("Rate", kPanelControlColumn);
	const auto current = std::ranges::find(kHackRfSampleRates, settings.sampleRate);
	int stop = static_cast<int>(current - kHackRfSampleRates.begin());
	if (_rateSlider.Render(stop, static_cast<int>(kHackRfSampleRates.size()),
			std::format("{:g} MS/s", settings.sampleRate / 1e6)))
		settings.sampleRate = kHackRfSampleRates[static_cast<size_t>(stop)];
}

void HackRfPanel::DrawFilter(HackRfSettings& settings)
{
	bevel::Form::Row("Filter", kPanelControlColumn);
	HackRfSettings automatic = settings;
	automatic.filterWidth = 0;
	_filterOptions.front().note = FormatMegahertz(HackRfFilterWidth(automatic));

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
	const std::string& serial = _source.SerialNumber();
	const std::string shownSerial =
		serial.size() > kShownSerialLength ? "…" + serial.substr(serial.size() - kShownSerialLength) : serial;
	bevel::Form::TextRow("Serial", shownSerial.c_str(), kSettingsControlColumn);
	// The HackRF changes to an external clock by itself
	bevel::Form::TextRow("Clock", _source.Report().hasExternalClock ? "CLKIN" : "Internal", kSettingsControlColumn);
	bevel::Form::Row("PPM", kSettingsControlColumn);
	_ppmField.Render(settings.ppm, -kHackRfMaxPpm, kHackRfMaxPpm);
	bevel::Form::Rule();

	const std::string firmware(_source.Report().firmware.View());
	if (bevel::Form::ButtonRow(firmware.empty() ? "" : ("fw " + firmware).c_str(), _resetButton))
		settings = {};
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("All settings of this HackRF back to their defaults");
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void RegisterHackRf(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(std::make_unique<HackRfProvider>(std::make_unique<HackRfLibrary>()));
	panels.Add(HackRfSource::kTypeId, [](IModule& module) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<HackRfPanel>(static_cast<HackRfSource&>(module));
	});
}

} // namespace modules
