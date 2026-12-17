// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Decibels.hpp"

#include <algorithm>

namespace modules
{

// From an amplitude, where 1 is the full scale, to a part of the width of a meter that shows so many dB below it
inline float ToMeter(float amplitude, float rangeDb)
{
	return amplitude > 0 ? std::max(0.0f, 1 + base::AmplitudeToDb(amplitude) / rangeDb) : 0;
}

} // namespace modules
