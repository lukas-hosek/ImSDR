// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cmath>
#include <format>
#include <string>

namespace base
{

// "98.7 MHz", with as many digits as a whole number of Hz needs
inline std::string MegahertzText(double hz)
{
	return std::format("{:.11g} MHz", std::round(hz) / 1e6);
}

} // namespace base
