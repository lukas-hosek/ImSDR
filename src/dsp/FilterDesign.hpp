// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>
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

// For a filter before the sample rate is divided by factor: everything up to the passband's edge stays as it is, and
// only what would be folded onto it is suppressed, by at least 84 dB. What lies between is up to a later filter, which
// makes this one short. Its length is even, and a multiple of lengthStep.
std::vector<double> DesignDecimation(int factor, double passband, size_t lengthStep);

// The matched filter for symbols with this pulse, sent as well as received: a root raised cosine. An odd length, and an
// output as strong as the input at 0 Hz.
std::vector<float> DesignRootRaisedCosine(double rollOff, double samplesPerSymbol, size_t length);

} // namespace dsp
