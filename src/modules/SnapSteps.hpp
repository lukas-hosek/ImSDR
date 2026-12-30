// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace modules
{

// Hz: the grids of the Snap to list. 9 kHz and 10 kHz are those of AM broadcasting, 6.25, 12.5 and 25 kHz the channels
// of two-way radio, and a third of 25 kHz those of the air band in Europe, "8.33 kHz".
constexpr std::array<double, 13> kSnapSteps = {
	10, 100, 1'000, 5'000, 6'250, 25'000.0 / 3, 9'000, 10'000, 12'500, 25'000, 50'000, 100'000, 200'000};

// The nearest one to what a file says
inline double LimitSnapStep(double hz, double defaultStep)
{
	if (!std::isfinite(hz))
		return defaultStep;
	return *std::ranges::min_element(kSnapSteps, {}, [hz](double step) { return std::abs(step - hz); });
}

} // namespace modules
