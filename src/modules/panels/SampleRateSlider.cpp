// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/SampleRateSlider.hpp"

#include "modules/panels/IModulePanel.hpp"

#include <algorithm>
#include <format>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>

namespace modules
{

void SampleRateSlider::Render(double& sampleRate, std::span<const double> rates, bool isLocked)
{
	bevel::Form::Row("Rate", kPanelControlColumn);
	const bevel::GreyedOut greyedOut(isLocked);
	int stop = static_cast<int>(std::ranges::find(rates, sampleRate) - rates.begin());
	if (_slider.Render(stop, static_cast<int>(rates.size()), std::format("{:g} MS/s", sampleRate / 1e6)))
		sampleRate = rates[static_cast<size_t>(stop)];
}

} // namespace modules
