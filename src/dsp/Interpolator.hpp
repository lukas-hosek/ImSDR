// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <complex>
#include <cstddef>
#include <span>

namespace dsp
{

// Reads a signal at any evenly spaced places, also between its samples. Unlike the Resampler, it has the whole signal
// at once, and can begin anywhere.
class Interpolator final
{
public:
	// length: of the filter, a multiple of 4. The signal stays intact up to 0.5 - 2.5 / length of the sample rate.
	explicit Interpolator(size_t length);

	// The value at the place first + i * step for each results[i], in samples. It is 0 near the ends and beyond them,
	// where the filter would need samples that aren't there.
	void Read(std::span<const std::complex<float>> samples, double first, double step,
		std::span<std::complex<float>> results) const;

private:
	size_t _length;
	// The filter for evenly spaced places between two samples. Each coefficient is there twice in a row.
	base::AlignedBuffer<float> _filters;
};

} // namespace dsp
