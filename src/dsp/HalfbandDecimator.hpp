// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/CacheLine.hpp"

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
	explicit HalfbandDecimator(double passband);

	// Returns how many samples it wrote: one for two, also across calls. output may be the same memory as input.
	int Process(std::span<const std::complex<float>> input, std::complex<float>* output);
	void Reset();

private:
	size_t ProcessPiece(std::span<const std::complex<float>> input, std::complex<float>* output);
	void Split(std::span<const std::complex<float>> input);
	void Calculate(size_t position, std::complex<float>* results) const;

	// Those at the distance 1, 3, 5, ... from the middle one, which is always 0.5
	std::vector<float> _coefficients;
	// The input, split into its even and odd samples. Their first parts are left over from the piece before.
	base::AlignedBuffer<std::complex<float>, base::kPageSize> _even;
	base::AlignedBuffer<std::complex<float>, base::kPageSize> _odd;
	size_t _evenCount = 0;
	size_t _oddCount = 0;
	bool _isNextOdd = false;
};

} // namespace dsp
