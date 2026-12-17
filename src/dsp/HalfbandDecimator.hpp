// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <complex>
#include <span>
#include <vector>

namespace dsp
{

// Halves the sample rate. Every second coefficient of a half-band filter is zero and the others are symmetric, which
// saves three quarters of the work.
class HalfbandDecimator final
{
public:
	// passband: up to this frequency the signal stays intact, as a part of the input's sample rate. Below 0.25.
	// What would be folded onto it is suppressed by at least 78 dB.
	HalfbandDecimator(double passband, int maxInputSamples);

	// Returns how many samples it wrote: one for two, also across calls. output may be the same memory as input.
	int Process(std::span<const std::complex<float>> input, std::complex<float>* output);
	void Reset();

private:
	void Split(std::span<const std::complex<float>> input);

	// Those at the distance 1, 3, 5, ... from the middle one, which is always 0.5
	std::vector<float> _coefficients;
	// The input, split into its even and odd samples. Their first parts are left over from the call before.
	base::AlignedBuffer<std::complex<float>> _even;
	base::AlignedBuffer<std::complex<float>> _odd;
	size_t _evenCount = 0;
	size_t _oddCount = 0;
	bool _isNextOdd = false;
};

// Divides the sample rate by a power of two. The outer 10% of the new span are not free of folded signals.
class HalfbandCascade final
{
public:
	HalfbandCascade(int factor, int maxInputSamples);

	// Returns how many samples it wrote to output, which may be the same memory as samples. Those are overwritten: the
	// stages before the last one need more room for their results than there is in output.
	int Process(std::span<std::complex<float>> samples, std::complex<float>* output);
	void Reset();

private:
	std::vector<HalfbandDecimator> _stages;
};

} // namespace dsp
