// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/panels/CorrectionKeys.hpp"
#include "modules/panels/DecimationKeys.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "modules/panels/RailIcons.hpp"
#include "modules/sources/hackrf/HackRfSource.hpp"

#include <imgui_bevel/ComboBox.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/LevelMeter.hpp>
#include <imgui_bevel/NumberField.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <imgui_bevel/StopSlider.hpp>
#include <vector>

namespace modules
{

class HackRfPanel final : public IModulePanel
{
public:
	explicit HackRfPanel(HackRfSource& source);

	std::string Title() const override { return "HACKRF ONE"; }
	std::string Summary() const override;
	bevel::IconPainter RailIcon() const override { return icons::DrawAntenna; }
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	bool IsLocked() const { return !_source.LockHolder().empty(); }
	void DrawGains(HackRfSettings& settings);
	void DrawSwitches(HackRfSettings& settings);
	void DrawAdcLevel();
	void DrawSampleRate(HackRfSettings& settings);
	void DrawFilter(HackRfSettings& settings);

	HackRfSource& _source;
	bevel::StopSlider _lnaSlider{"lna", true};
	bevel::StopSlider _vgaSlider{"vga"};
	bevel::KeyGroup _switches;
	CorrectionKeys _correctionKeys;
	bevel::LevelMeter _adcMeter;
	bevel::StopSlider _rateSlider{"rate", true};
	bevel::ComboBox _filterList{"filter"};
	std::vector<bevel::ComboOption> _filterOptions; // the automatic one first
	DecimationKeys _decimationKeys{kHackRfMaxDecimation};
	bevel::NumberField _ppmField{"ppm"};
	bevel::PushButton _resetButton{"Reset"};
};

void RegisterHackRf(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
