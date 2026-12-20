// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "modules/panels/RailIcons.hpp"
#include "modules/panels/RecordingRows.hpp"

#include <array>
#include <imgui_bevel/Checkbox.hpp>
#include <imgui_bevel/ComboBox.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/LevelMeter.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <imgui_bevel/StopSlider.hpp>
#include <imgui_bevel/TextField.hpp>
#include <string>
#include <vector>

namespace modules
{

class RadioPanel final : public IModulePanel
{
public:
	RadioPanel(RadioModule& radio, IPanelHost& host);

	std::string Title() const override;
	std::string Summary() const override;
	bevel::IconPainter RailIcon() const override { return icons::DrawWave; }
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	void DrawFilter(RadioSettings& settings);
	void DrawSquelch(RadioSettings& settings);
	void DrawVolume(RadioSettings& settings);
	void DrawAudioLevel();
	void DrawRds();
	void DrawModeSettings(RadioSettings& settings);
	void DrawAutomaticGainSettings(RadioSettings& settings);
	void DrawToneSquelch(RadioSettings& settings);
	void DrawNoiseBlanker(bool& isOn);
	void DrawNotch(bool& isOn);
	void DrawRecordingSettings(RadioSettings& settings);
	void DrawRadioSettings(RadioSettings& settings);

	RadioModule& _radio;
	IPanelHost& _host;
	bevel::KeyGroup _modeKeys;
	std::array<bevel::KeyGroup, kRadioModes.size()> _filterKeys;
	bevel::StopSlider _squelchSlider{"squelch"};
	bevel::StopSlider _volumeSlider{"volume"};
	bevel::LevelMeter _audioMeter;

	// Popover
	bevel::KeyGroup _wfmDeEmphasisKeys;
	bevel::Checkbox _stereoBox{"stereo"};
	bevel::Checkbox _rdsBox{"rds"};
	bevel::KeyGroup _nfmDeEmphasisKeys;
	bevel::Checkbox _subAudioBox{"sub-audio"};
	bevel::ComboBox _toneList{"tone squelch"};
	std::vector<std::string> _toneOptions; // off first
	bevel::KeyGroup _amDetectorKeys;
	// Of the mode that is shown
	bevel::Checkbox _blankerBox{"noise blanker"};
	bevel::Checkbox _notchBox{"notch"};
	bevel::KeyGroup _noiseReductionKeys;
	bevel::KeyGroup _cwPitchKeys;
	bevel::Checkbox _peakFilterBox{"peak filter"};
	bevel::KeyGroup _agcKeys;
	bevel::StopSlider _agcHangSlider{"agc hang"};
	bevel::StopSlider _agcDecaySlider{"agc decay"};
	bevel::StopSlider _agcMaxGainSlider{"agc max gain"};
	bevel::StopSlider _agcGainSlider{"agc gain"}; // while it is off
	bevel::ComboBox _formatList{"format"};
	RecordingRows _recordingRows;
	bevel::Checkbox _whenOpenBox{"when open"};
	bevel::TextField _labelField{"label"};
	bevel::ComboBox _snapList{"snap"};
	std::vector<std::string> _snapOptions; // of kSnapSteps
	bevel::PushButton _resetButton{"Reset"};
};

void RegisterRadio(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
