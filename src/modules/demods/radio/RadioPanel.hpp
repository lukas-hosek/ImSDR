// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "modules/panels/PanelRegistry.hpp"

#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/LevelMeter.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <imgui_bevel/StopSlider.hpp>

namespace modules
{

class RadioPanel final : public IModulePanel
{
public:
	explicit RadioPanel(RadioModule& radio);

	std::string Title() const override;
	std::string Summary() const override;
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	void DrawVolume(RadioSettings& settings);
	void DrawAudioLevel();

	RadioModule& _radio;
	bevel::KeyGroup _filterKeys;
	bevel::StopSlider _volumeSlider{"volume"};
	bevel::LevelMeter _audioMeter;
	bevel::KeyGroup _deEmphasisKeys;
	bevel::PushButton _resetButton{"Reset"};
};

void RegisterRadio(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
