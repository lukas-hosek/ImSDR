// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfPanel.hpp"

#include "base/FrequencyText.hpp"
#include "modules/panels/RecordingText.hpp"
#include "modules/panels/SdrText.hpp"
#include "modules/sources/hackrf/HackRfLibrary.hpp"

#include <format>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace modules
{

// In the order of their keys
enum HackRfSwitch
{
	kPreampSwitch,
	kBiasTeeSwitch
};

HackRfPanel::HackRfPanel(HackRfSource& source)
	: _source(source), _switches("switches", {{"Preamp"}, {"Bias-T"}})
{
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
	bevel::Form::Rule(kPanelRuleMargin);
	_rateSlider.Render(settings.sampleRate, kHackRfSampleRates, IsLocked());
	_decimationKeys.Render(settings.decimation, IsLocked());
	DrawFilter(settings);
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

void HackRfPanel::DrawFilter(HackRfSettings& settings)
{
	const double width = HackRfFilterWidth(settings);
	_filterSlider.Render(settings.filterWidth, width, kHackRfFilterWidths, base::MegahertzText(width),
		"Up to three quarters of the rate", IsLocked());
}

void HackRfPanel::DrawSettings()
{
	HackRfSettings settings = _source.Settings();
	bevel::Form::Section("DEVICE");
	SdrDeviceRows::RenderSerial(_source.SerialNumber());
	// The HackRF changes to an external clock by itself
	bevel::Form::TextRow("Clock", _source.Report().hasExternalClock ? "CLKIN" : "Internal", kSettingsControlColumn);
	_deviceRows.RenderPpm(settings.ppm, kHackRfMaxPpm, IsLocked());
	if (_deviceRows.RenderFooter(FirmwareText(_source.Report().firmware.View()), IsLocked()))
		settings = {};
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
