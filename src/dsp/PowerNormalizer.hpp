// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <complex>
#include <cstddef>
#include <span>

namespace dsp
{

// Gives a signal an average power of 1 around each sample, however it fades. It has the whole signal at once, so it
// needs no control loop.
class PowerNormalizer final
{
public:
	// reach: how many samples on each side count for the average
	PowerNormalizer(size_t reach, size_t maxSamples);

	// In place. Beyond the ends, there is silence.
	void Process(std::span<std::complex<float>> samples);

private:
	size_t _reach;
	base::AlignedBuffer<float> _powers; // of the samples, with silence on both sides
};

} // namespace dsp
