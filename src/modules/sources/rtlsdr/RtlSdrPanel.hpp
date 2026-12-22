// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/panels/AdcMeter.hpp"
#include "modules/panels/CorrectionKeys.hpp"
#include "modules/panels/DecimationKeys.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "modules/panels/RailIcons.hpp"
#include "modules/panels/SdrDeviceRows.hpp"
#include "modules/sources/rtlsdr/RtlSdrSource.hpp"

#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/StopSlider.hpp>

namespace modules
{

class RtlSdrPanel final : public IModulePanel
{
public:
	explicit RtlSdrPanel(RtlSdrSource& source);

	std::string Title() const override { return "RTL-SDR"; }
	std::string Summary() const override;
	bevel::IconPainter RailIcon() const override { return icons::DrawAntenna; }
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	bool IsLocked() const { return !_source.LockHolder().empty(); }
	void DrawGain(RtlSdrSettings& settings);
	void DrawBiasTee(RtlSdrSettings& settings);
	void DrawCorrections(RtlSdrSettings& settings);
	void DrawSampleRate(RtlSdrSettings& settings);
	void DrawFilter(RtlSdrSettings& settings);
	std::string DirectSamplingText() const;

	RtlSdrSource& _source;
	bevel::StopSlider _gainSlider{"gain"};
	bevel::KeyGroup _biasTeeKey{"bias-t", {{"Bias-T"}}};
	CorrectionKeys _correctionKeys{false};
	AdcMeter _adcMeter{127.5f / 128.0f, 6}; // of cu8
	bevel::StopSlider _rateSlider{"rate", true};
	DecimationKeys _decimationKeys{kRtlSdrMaxDecimation};
	bevel::KeyGroup _filterKeys;
	SdrDeviceRows _deviceRows{"RTL-SDR"};
};

void RegisterRtlSdr(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
