// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/airspy/AirspyPanel.hpp"

#include "modules/panels/RecordingText.hpp"
#include "modules/panels/SdrText.hpp"
#include "modules/sources/airspy/AirspyLibrary.hpp"

#include <algorithm>
#include <format>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace modules
{

// One of the gain modes, in the order of their keys
struct AirspyGainModeKey
{
	AirspyGainMode mode;
	const char* hint;
};

constexpr AirspyGainModeKey kAirspyGainModeKeys[] = {
	{AirspyGainMode::Sensitive, "For weak signals"},
	{AirspyGainMode::Linear, "For strong signals nearby"},
	{AirspyGainMode::Manual, "Each stage by hand"},
};

static std::vector<bevel::KeySpec> MakeAirspyGainModeKeys()
{
	std::vector<bevel::KeySpec> keys;
	for (const AirspyGainModeKey& key : kAirspyGainModeKeys)
		keys.push_back({std::string(NameOf(key.mode))});
	return keys;
}

static std::vector<bevel::KeySpec> MakeAirspyRateKeys()
{
	std::vector<bevel::KeySpec> keys;
	for (const double rate : kAirspySampleRates)
		keys.push_back({std::format("{:g}", rate / 1e6)});
	return keys;
}

// Steps from 0 to the highest, as the tuner's gains have no unit
static std::string AirspyGainText(int gain, int highest)
{
	return std::format("{} / {}", gain, highest);
}

AirspyPanel::AirspyPanel(AirspySource& source)
	: _source(source), _gainModeKeys("gain mode", MakeAirspyGainModeKeys()), _rateKeys("rate", MakeAirspyRateKeys())
{
}

std::string AirspyPanel::Warning() const
{
	const bool hasRate = AirspyFirmwareHasRate(_source.Report().firmware.View(), _source.Settings().sampleRate);
	return hasRate ? "" : "firmware too old";
}

void AirspyPanel::DrawBody()
{
	AirspySettings settings = _source.Settings();
	DrawGain(settings);
	DrawBiasTee(settings);
	_adcMeter.Render(_source.AdcLevel());
	bevel::Form::Rule(kPanelRuleMargin);
	DrawSampleRate(settings);
	_decimationKeys.Render(settings.decimation, IsLocked());
	DrawFilter(settings);
	bevel::Form::Caption(SpanText(settings.sampleRate, settings.decimation).c_str());
	if (IsLocked())
		bevel::Form::LockNote(LockText(_source.LockHolder()).c_str());
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void AirspyPanel::DrawGain(AirspySettings& settings)
{
	const auto* const current = std::ranges::find(kAirspyGainModeKeys, settings.gainMode, &AirspyGainModeKey::mode);
	const int picked = bevel::Form::KeyRow(
		"Gain", _gainModeKeys, 1u << (current - std::begin(kAirspyGainModeKeys)), kPanelControlColumn);
	if (picked >= 0)
		SetAirspyGainMode(settings, kAirspyGainModeKeys[picked].mode);
	if (_gainModeKeys.HoveredKey() >= 0)
		bevel::Tooltip(kAirspyGainModeKeys[_gainModeKeys.HoveredKey()].hint);

	if (settings.gainMode == AirspyGainMode::Manual)
	{
		DrawStage(_lna, settings.manualGains.lna, kAirspyMaxGains.lna, &settings.isLnaAutomatic);
		DrawStage(_mixer, settings.manualGains.mixer, kAirspyMaxGains.mixer, &settings.isMixerAutomatic);
		DrawStage(_vga, settings.manualGains.vga, kAirspyMaxGains.vga, nullptr);
		return;
	}
	bevel::Form::Row("Level", kPanelControlColumn);
	_levelSlider.Render(
		settings.gainLevel, kAirspyMaxGainLevel + 1, AirspyGainText(settings.gainLevel, kAirspyMaxGainLevel));
}

void AirspyPanel::DrawStage(SliderRow& row, int& gain, int highest, bool* isAutomatic)
{
	const std::string text = isAutomatic != nullptr && *isAutomatic ? "auto" : AirspyGainText(gain, highest);
	DrawSliderRow(row, gain, highest + 1, text, isAutomatic, "The tuner sets this stage by itself");
}

void AirspyPanel::DrawBiasTee(AirspySettings& settings)
{
	if (bevel::Form::KeyRow("RF", _biasTeeKey, settings.biasTee ? 1u : 0u, kPanelControlColumn) == 0)
		settings.biasTee = !settings.biasTee;
	if (_biasTeeKey.HoveredKey() == 0)
		bevel::Tooltip("Puts 4.5 V on the antenna port");
}

void AirspyPanel::DrawSampleRate(AirspySettings& settings)
{
	const auto current = std::ranges::find(kAirspySampleRates, settings.sampleRate);
	const int picked = bevel::Form::KeyRow("Rate", _rateKeys, 1u << (current - kAirspySampleRates.begin()),
		kPanelControlColumn, IsLocked() ? ~0u : 0u);
	bevel::Form::Unit("MS/s");
	if (picked >= 0)
		settings.sampleRate = kAirspySampleRates[static_cast<size_t>(picked)];
}

void AirspyPanel::DrawFilter(AirspySettings& settings)
{
	const std::span<const double> widths = AirspyFilterWidths(settings.sampleRate);
	const double width = AirspyFilterWidth(settings);
	const int current = static_cast<int>(std::ranges::find(widths, width) - widths.begin());
	int picked = current;
	const bool wasAutomatic = settings.filterWidth == 0;
	bool isAutomatic = wasAutomatic;
	DrawSliderRow(_filter, picked, static_cast<int>(widths.size()), std::format("{:.1f} MHz", width / 1e6),
		&isAutomatic, "Chosen by the rate and the decimation", IsLocked());
	if (isAutomatic)
		settings.filterWidth = 0;
	else if (wasAutomatic || picked != current) // otherwise the wish stays, which this rate may not have
		settings.filterWidth = widths[static_cast<size_t>(picked)];
}

void AirspyPanel::DrawSliderRow(SliderRow& row, int& index, int stopCount, const std::string& text, bool* isAutomatic,
	const char* hint, bool isLocked)
{
	// Also without its key, so that the sliders of all such rows are equally long
	bevel::Form::Row(row.label.c_str(), kPanelControlColumn, row.automaticKey);
	{
		const bevel::GreyedOut greyedOut(isLocked || (isAutomatic != nullptr && *isAutomatic));
		row.slider.Render(index, stopCount, text);
	}
	if (isAutomatic == nullptr)
		return;
	if (bevel::Form::KeysAtEnd(row.automaticKey, *isAutomatic ? 1u : 0u, isLocked ? 1u : 0u) == 0)
		*isAutomatic = !*isAutomatic;
	if (row.automaticKey.HoveredKey() == 0)
		bevel::Tooltip(hint);
}

void AirspyPanel::DrawSettings()
{
	AirspySettings settings = _source.Settings();
	bevel::Form::Section("DEVICE");
	SdrDeviceRows::RenderSerial(_source.SerialNumber());
	_deviceRows.RenderPpm(settings.ppm, kAirspyMaxPpm, IsLocked());
	if (_deviceRows.RenderFooter(FirmwareText(_source.Report().firmware.View()), IsLocked()))
		settings = {};
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void RegisterAirspy(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(std::make_unique<AirspyProvider>(std::make_unique<AirspyLibrary>()));
	panels.Add(AirspySource::kTypeId, [](IModule& module, IPanelHost&) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<AirspyPanel>(static_cast<AirspySource&>(module));
	});
}

} // namespace modules
