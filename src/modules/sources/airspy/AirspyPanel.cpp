// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/airspy/AirspyPanel.hpp"

#include "modules/panels/RecordingText.hpp"
#include "modules/panels/SdrText.hpp"
#include "modules/sources/airspy/AirspyLibrary.hpp"

#include <algorithm>
#include <format>
#include <imgui.h>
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
		keys.push_back({std::format("{:g} MS/s", rate / 1e6)});
	return keys;
}

// Steps from 0 to the highest, as the tuner's gains have no unit
static void DrawAirspyGainSlider(bevel::StopSlider& slider, int& gain, int highest, bool isAutomatic = false)
{
	const bevel::GreyedOut greyedOut(isAutomatic);
	slider.Render(gain, highest + 1, isAutomatic ? "auto" : std::format("{} / {}", gain, highest));
}

AirspyPanel::AirspyPanel(AirspySource& source)
	: _source(source), _gainModeKeys("gain mode", MakeAirspyGainModeKeys()), _rateKeys("rate", MakeAirspyRateKeys())
{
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
	DrawAirspyGainSlider(_levelSlider, settings.gainLevel, kAirspyMaxGainLevel);
}

void AirspyPanel::DrawStage(GainStage& stage, int& gain, int highest, bool* isAutomatic)
{
	// Also without its key, so that all three sliders are equally long
	bevel::Form::Row(stage.label.c_str(), kPanelControlColumn, stage.automaticKey);
	DrawAirspyGainSlider(stage.slider, gain, highest, isAutomatic != nullptr && *isAutomatic);
	if (isAutomatic == nullptr)
		return;
	if (bevel::Form::KeysAtEnd(stage.automaticKey, *isAutomatic ? 1u : 0u) == 0)
		*isAutomatic = !*isAutomatic;
	if (stage.automaticKey.HoveredKey() == 0)
		bevel::Tooltip("The tuner sets this stage by itself");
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
	if (picked >= 0)
		settings.sampleRate = kAirspySampleRates[static_cast<size_t>(picked)];
}

void AirspyPanel::DrawSettings()
{
	AirspySettings settings = _source.Settings();
	bevel::Form::Section("DEVICE");
	SdrDeviceRows::RenderSerial(_source.SerialNumber());
	bevel::Form::Row("USB packing", kSettingsControlColumn);
	{
		const bevel::GreyedOut greyedOut(IsLocked());
		_packingBox.Render(settings.usbPacking, settings.usbPacking ? "on" : "off");
	}
	if (ImGui::IsItemHovered())
		bevel::Tooltip("Sends the 12-bit samples without gaps: 30 instead of 40 MB/s at 10 MS/s");
	_deviceRows.RenderPpm(settings.ppm, kAirspyMaxPpm, IsLocked());
	if (_deviceRows.RenderFooter(_source.Report().firmware.View(), IsLocked()))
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
