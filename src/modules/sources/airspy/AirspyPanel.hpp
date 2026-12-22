// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/panels/AdcMeter.hpp"
#include "modules/panels/DecimationKeys.hpp"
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
	std::string Summary() const override { return {}; } // the title is enough
	bevel::IconPainter RailIcon() const override { return icons::DrawAntenna; }
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	// The row of one of the tuner's stages
	struct GainStage
	{
		explicit GainStage(const std::string& label)
			: label(label), slider(label), automaticKey(label + " auto", {{"Auto"}})
		{
		}

		const std::string label;
		bevel::StopSlider slider;
		bevel::KeyGroup automaticKey;
	};

	bool IsLocked() const { return !_source.LockHolder().empty(); }
	void DrawGain(AirspySettings& settings);
	// Without isAutomatic, the stage has no key, because the tuner can't set it by itself
	static void DrawStage(GainStage& stage, int& gain, int highest, bool* isAutomatic);
	void DrawBiasTee(AirspySettings& settings);
	void DrawSampleRate(AirspySettings& settings);

	AirspySource& _source;
	bevel::KeyGroup _gainModeKeys;
	bevel::StopSlider _levelSlider{"level"};
	GainStage _lna{"LNA"};
	GainStage _mixer{"Mixer"};
	GainStage _vga{"VGA"};
	bevel::KeyGroup _biasTeeKey{"bias-t", {{"Bias-T"}}};
	// The signal clips in the device at -3.6 dB, before it reaches the converter's full scale. The headroom is larger
	// than the HackRF's, because strong stations overload this receiver even earlier.
	AdcMeter _adcMeter{0.664f, 10};
	bevel::KeyGroup _rateKeys;
	DecimationKeys _decimationKeys{kAirspyMaxDecimation};
	bevel::Checkbox _packingBox{"usb packing"};
	SdrDeviceRows _deviceRows{"Airspy"};
};

void RegisterAirspy(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
