// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <span>

namespace dsp
{

// Lets through only a narrow band around 0 Hz, where a CW signal is before it is moved up to its pitch. Narrower than
// any filter of the channel, and without their steep edges, so that the keying stays clean.
class PeakFilter final
{
public:
	explicit PeakFilter(double sampleRate);

	// In place
	void Process(std::span<std::complex<float>> samples);
	void Reset(); // for another signal

private:
	float _share;
	std::complex<float> _first; // of the two one-pole filters
	std::complex<float> _second;
};

} // namespace dsp
