// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <vector>

namespace dsp
{

// Coefficients are calculated when a run starts, so none of this has to be fast.
// All frequencies are parts of the sample rate, 0 to 0.5.

// For a filter with this much suppression and this distance between passband and stopband
int KaiserLength(double stopbandDb, double transition);

// One value of the Kaiser window, for a position from -1 to 1
double KaiserWindow(double position, double stopbandDb);

// The upper half of a half-band filter's coefficients that aren't zero: those at the distance 1, 3, 5, ...
// The one in the middle is 0.5.
std::vector<float> DesignHalfband(double passband, double stopbandDb);

} // namespace dsp
