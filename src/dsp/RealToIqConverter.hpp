// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace dsp
{

// Makes IQ samples from the real ones of a receiver that has only one converter, at half their rate.
// The spectrum is turned around: what is at 0 Hz in the real signal ends up at the upper edge, and what is at half its
// rate at the lower one. The tuner of such a receiver delivers it mirrored, so it comes out upright.
class RealToIqConverter final
{
public:
	// Every input has a multiple of this length
	static constexpr size_t kInputStep = 16;
	// Of the span, around the centre: here, mirror images are suppressed by at least 78 dB
	static constexpr double kCleanShare = 0.95;

	explicit RealToIqConverter(int maxInputSamples);

	// output gets as many numbers as input: I and Q of half as many samples. A carrier has half the amplitude there
	// that it has in the input. This leaves room for clipped signals, whose I goes far beyond the input's peaks:
	// limiting it makes mirror images.
	void Process(std::span<const int16_t> input, int16_t* output);
	// Instead of Process() if nobody needs the result: what comes next is right all the same
	void Skip(std::span<const int16_t> input);
	void Reset();

private:
	void Split(std::span<const int16_t> input);
	void DropUsed(size_t count);

	// Those of a half-band filter at the distance 1, 3, 5, ... from the middle one, relative to it
	std::vector<float> _coefficients;
	// The even and the odd samples, after they were shifted by a quarter of their rate. This makes the even ones real
	// and the odd ones imaginary. The first parts are left over from the call before.
	base::AlignedBuffer<float> _even;
	base::AlignedBuffer<float> _odd;
};

} // namespace dsp
