// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <complex>
#include <span>

namespace dsp
{

// Weighs each sample and those before it with a fixed set of coefficients, which may also be complex
class FirFilter final
{
public:
	FirFilter(size_t length, int maxInputSamples);

	size_t Length() const { return _real.Size(); }
	// delay: 0 for the coefficient of the newest sample, up to Length() - 1
	void SetCoefficient(size_t delay, std::complex<double> value);
	void Process(std::span<std::complex<float>> samples);
	void Reset(); // as if there had been silence before

private:
	// Of the oldest sample first, because the samples are in that order
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	base::AlignedBuffer<std::complex<float>> _samples; // starts with those from the call before
};

} // namespace dsp
