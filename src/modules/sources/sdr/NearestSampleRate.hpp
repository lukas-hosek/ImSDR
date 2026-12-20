// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <algorithm>
#include <cmath>
#include <span>

namespace modules
{

// Of those that a device has
inline double NearestSampleRate(std::span<const double> rates, double wanted)
{
	return *std::ranges::min_element(rates, {}, [wanted](double rate) { return std::abs(rate - wanted); });
}

} // namespace modules
