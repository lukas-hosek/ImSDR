// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <span>

namespace dsp
{

// Turns the frequency of a signal into a level
class FmDemodulator final
{
public:
	// deviation: the distance from the centre in Hz that gives the level 1
	FmDemodulator(double sampleRate, double deviation);

	// Writes one level for each sample. Without any signal it is 0.
	void Process(std::span<const std::complex<float>> samples, float* levels);

private:
	float _scale;
	std::complex<float> _last; // sample of the call before
};

} // namespace dsp
