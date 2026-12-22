// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui_bevel/StopSlider.hpp>
#include <span>

namespace modules
{

// The row of a panel in which the user chooses one of a source's sample rates, where there are too many for keys
class SampleRateSlider final
{
public:
	// The rate has to be one of these
	void Render(double& sampleRate, std::span<const double> rates, bool isLocked);

private:
	bevel::StopSlider _slider{"rate", true};
};

} // namespace modules
