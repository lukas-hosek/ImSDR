// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <span>

namespace dsp
{

// Removes the constant part of a signal, which shows as a spike in the middle of the spectrum.
// It follows the average of short pieces and subtracts a line between two averages, so there are no steps.
class DcBlock final
{
public:
	explicit DcBlock(double sampleRate) : _sampleRate(sampleRate) {}

	void Process(std::span<std::complex<float>> samples);
	void Reset() { _hasAverage = false; }

private:
	double _sampleRate;
	std::complex<float> _average;
	bool _hasAverage = false;
};

} // namespace dsp
