// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrPanel.hpp"

#include "base/FrequencyText.hpp"
#include "modules/panels/RecordingText.hpp"
#include "modules/panels/SdrText.hpp"
#include "modules/sources/rtlsdr/RtlSdrLibrary.hpp"

#include <algorithm>
#include <format>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace modules
{

// In the order of kRtlSdrFilterWidths
constexpr const char* kRtlSdrFilterHints[] = {
	"Keeps out what lies outside of the span, but only 1.8 MHz of it stay usable",
	"The whole usable span",
};

static std::vector<bevel::KeySpec> MakeRtlSdrFilterKeys()
{
	std::vector<bevel::KeySpec> keys;
	for (const double width : kRtlSdrFilterWidths)
		keys.push_back({std::format("{:.1f}", width / 1e6)});
	return keys;
}

static std::string RtlSdrGainText(int gain)
{
	return std::format("{:.1f} dB", gain / 10.0);
}

RtlSdrPanel::RtlSdrPanel(RtlSdrSource& source) : _source(source), _filterKeys("filter", MakeRtlSdrFilterKeys())
{
}

std::string RtlSdrPanel::Summary() const
{
	const RtlSdrSettings& settings = _source.Settings();
	const std::string gain = _source.IsDirectSampling() ? "HF" : "Gain " + RtlSdrGainText(settings.gain);
	return std::format("{} · {:g} MS/s", gain, settings.sampleRate / 1e6);
}

void RtlSdrPanel::DrawBody()
{
	RtlSdrSettings settings = _source.Settings();
	DrawGain(settings);
	DrawBiasTee(settings);
	DrawCorrections(settings);
	_adcMeter.Render(_source.AdcLevel());
	bevel::Form::Rule(kPanelRuleMargin);
	DrawSampleRate(settings);
	_decimationKeys.Render(settings.decimation, IsLocked());
	DrawFilter(settings);
	bevel::Form::Caption(SpanText(settings.sampleRate, settings.decimation).c_str());
	if (_source.IsDirectSampling())
		bevel::Form::Caption(DirectSamplingText().c_str());
	if (IsLocked())
		bevel::Form::LockNote(LockText(_source.LockHolder()).c_str());
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void RtlSdrPanel::DrawGain(RtlSdrSettings& settings)
{
	const bool isAutomatic = _source.IsDirectSampling();
	bevel::Form::Row("Gain", kPanelControlColumn);
	const bevel::GreyedOut greyedOut(isAutomatic);
	int stop = static_cast<int>(std::ranges::find(kRtlSdrGains, settings.gain) - kRtlSdrGains.begin());
	if (_gainSlider.Render(
			stop, static_cast<int>(kRtlSdrGains.size()), isAutomatic ? "auto" : RtlSdrGainText(settings.gain)))
		settings.gain = kRtlSdrGains[static_cast<size_t>(stop)];
}

void RtlSdrPanel::DrawBiasTee(RtlSdrSettings& settings)
{
	if (bevel::Form::KeyRow("RF", _biasTeeKey, settings.biasTee ? 1u : 0u, kPanelControlColumn) == 0)
		settings.biasTee = !settings.biasTee;
	if (_biasTeeKey.HoveredKey() == 0)
		bevel::Tooltip("Puts 4.5 V on the antenna port");
}

void RtlSdrPanel::DrawCorrections(RtlSdrSettings& settings)
{
	IqCorrections corrections = {.dcBlock = settings.dcBlock};
	_correctionKeys.Render(corrections);
	settings.dcBlock = corrections.dcBlock;
}

void RtlSdrPanel::DrawSampleRate(RtlSdrSettings& settings)
{
	bevel::Form::Row("Rate", kPanelControlColumn);
	const bevel::GreyedOut greyedOut(IsLocked());
	const auto current = std::ranges::find(kRtlSdrSampleRates, settings.sampleRate);
	int stop = static_cast<int>(current - kRtlSdrSampleRates.begin());
	if (_rateSlider.Render(stop, static_cast<int>(kRtlSdrSampleRates.size()),
			std::format("{:g} MS/s", settings.sampleRate / 1e6)))
		settings.sampleRate = kRtlSdrSampleRates[static_cast<size_t>(stop)];
}

void RtlSdrPanel::DrawFilter(RtlSdrSettings& settings)
{
	const auto current = std::ranges::find(kRtlSdrFilterWidths, settings.filterWidth);
	const int picked = bevel::Form::KeyRow("Filter", _filterKeys, 1u << (current - kRtlSdrFilterWidths.begin()),
		kPanelControlColumn, IsLocked() || _source.IsDirectSampling() ? ~0u : 0u);
	bevel::Form::Unit("MHz");
	if (picked >= 0)
		settings.filterWidth = kRtlSdrFilterWidths[static_cast<size_t>(picked)];
	if (_filterKeys.HoveredKey() >= 0)
		bevel::Tooltip(kRtlSdrFilterHints[_filterKeys.HoveredKey()]);
}

std::string RtlSdrPanel::DirectSamplingText() const
{
	const std::optional<FrequencyRange> mirrored = _source.MirroredRange();
	if (!mirrored)
		return "HF without the tuner: the gain is automatic";
	return std::format("HF without the tuner: {:.11g} to {} is mirrored into this range", mirrored->lowest / 1e6,
		base::MegahertzText(mirrored->highest));
}

void RtlSdrPanel::DrawSettings()
{
	RtlSdrSettings settings = _source.Settings();
	const std::string_view tuner = _source.Report().tuner.View();
	bevel::Form::Section("DEVICE");
	SdrDeviceRows::RenderSerial(_source.SerialNumber());
	_deviceRows.RenderPpm(settings.ppm, kRtlSdrMaxPpm, IsLocked());
	if (_deviceRows.RenderFooter(tuner.empty() ? "" : std::format("{} tuner", tuner), IsLocked()))
		settings = {};
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void RegisterRtlSdr(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(std::make_unique<RtlSdrProvider>(std::make_unique<RtlSdrLibrary>()));
	panels.Add(RtlSdrSource::kTypeId, [](IModule& module, IPanelHost&) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<RtlSdrPanel>(static_cast<RtlSdrSource&>(module));
	});
}

} // namespace modules
