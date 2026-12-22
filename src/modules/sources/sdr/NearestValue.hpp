// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <algorithm>
#include <cmath>
#include <span>

namespace modules
{

// Of those that a device has, such as its sample rates
inline double NearestValue(std::span<const double> values, double wanted)
{
	return *std::ranges::min_element(values, {}, [wanted](double value) { return std::abs(value - wanted); });
}

} // namespace modules
