// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/panels/AdcMeter.hpp"
#include "modules/panels/AutomaticSlider.hpp"
#include "modules/panels/DecimationKeys.hpp"
#include "modules/panels/FilterSlider.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "modules/panels/RailIcons.hpp"
#include "modules/panels/SdrDeviceRows.hpp"
#include "modules/sources/airspy/AirspySource.hpp"

#include <imgui_bevel/Checkbox.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/StopSlider.hpp>

namespace modules
{

class AirspyPanel final : public IModulePanel
{
public:
	explicit AirspyPanel(AirspySource& source);

	std::string Title() const override { return "AIRSPY R2"; }
	std::string Warning() const override;
	std::string Summary() const override { return {}; } // the title is enough
	bevel::IconPainter RailIcon() const override { return icons::DrawAntenna; }
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	bool IsLocked() const { return !_source.LockHolder().empty(); }
	void DrawGain(AirspySettings& settings);
	// Without isAutomatic, the stage has no key, because the tuner can't set it by itself
	static void DrawStage(AutomaticSlider& row, int& gain, int highest, bool* isAutomatic);
	void DrawBiasTee(AirspySettings& settings);
	void DrawSampleRate(AirspySettings& settings);
	void DrawFilter(AirspySettings& settings);
	void DrawSpurs(AirspySettings& settings);

	AirspySource& _source;
	bevel::KeyGroup _gainModeKeys;
	bevel::StopSlider _levelSlider{"level"};
	AutomaticSlider _lna{"LNA"};
	AutomaticSlider _mixer{"Mixer"};
	AutomaticSlider _vga{"VGA"};
	bevel::KeyGroup _biasTeeKey{"bias-t", {{"Bias-T"}}};
	// The signal clips in the device at -3.6 dB, before it reaches the converter's full scale. The headroom is larger
	// than the HackRF's, because strong stations overload this receiver even earlier.
	AdcMeter _adcMeter{0.664f, 10};
	bevel::KeyGroup _rateKeys;
	DecimationKeys _decimationKeys{kAirspyMaxDecimation};
	FilterSlider _filterSlider;
	SdrDeviceRows _deviceRows{"Airspy"};
	bevel::Checkbox _spursBox{"spurs"};
};

void RegisterAirspy(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
