// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"

#include <cstddef>
#include <cstdint>

namespace dsp
{

// The arithmetic of RealToIqConverter12Bit: a half-band filter with 16-bit integers, for samples of 12 bits that were
// shifted by a quarter of their rate. This made the even ones real and the odd ones imaginary. The filter's middle
// coefficient takes only the odd ones, and all others that aren't zero only the even ones.
class RealToIqFilter12Bit final
{
public:
	static constexpr size_t kCoefficients = 56; // on each side
	// So many pairs of an even and an odd sample before a result count for it
	static constexpr size_t kReach = 2 * kCoefficients;
	static constexpr size_t kResultVectors = 4; // of one call

	// cleanShare: see RealToIqConverter12Bit
	explicit RealToIqFilter12Bit(double cleanShare);

	// Every vector has samples from the same 8 places in time, and the one after it has those that follow. next has
	// each even sample with the even one after it, previous each with the one before it, and pairs has both kinds of
	// samples. All three point to where the odd samples of the first results are. The results are I and Q with 16 bits,
	// at half the amplitude.
	void Process(const int16_t* next, const int16_t* previous, const int16_t* pairs, base::Shorts16* results) const;

private:
	static constexpr size_t kFactors = 60;

	base::AlignedBuffer<int16_t> _factors; // the coefficients as integers, in the order of their use
};

} // namespace dsp
