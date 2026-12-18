// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <algorithm>

namespace engine
{

// For what is read from a file. The dials can show this much, in Hz, and a converter can make the RF negative. Anything
// beyond is a damaged file.
inline constexpr double kHighestSavedFrequency = 99'999'999'999;

inline double LimitSavedFrequency(double hz) { return std::clamp(hz, -kHighestSavedFrequency, kHighestSavedFrequency); }

} // namespace engine
