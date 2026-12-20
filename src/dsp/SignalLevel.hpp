// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <cstdint>
#include <span>

namespace dsp
{

// How strong a signal is
struct SignalLevel
{
	float power = 0; // the average: 1 for a carrier at full scale
	float peak = 0; // the highest I or Q without its sign: 1 is the full scale
};

SignalLevel MeasureLevel(std::span<const std::complex<float>> samples);
// Of real samples, which only a receiver without IQ has. A carrier at full scale has the power 1 here as well.
SignalLevel MeasureLevel(std::span<const int16_t> samples);

} // namespace dsp
