// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/RealToIqFilter12Bit.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace dsp
{

// Makes IQ samples from the real ones of a receiver that has only one converter, at half their rate. That converter may
// have up to 12 bits: they are the upper ones of each sample's 16, and the lowest 4 don't count.
// The spectrum is turned around: what is at 0 Hz in the real signal ends up at the upper edge, and what is at half its
// rate at the lower one. The tuner of such a receiver delivers it mirrored, so it comes out upright.
class RealToIqConverter12Bit final
{
public:
	// Every input has a multiple of this length
	static constexpr size_t kInputStep = 16;
	// So many are processed at once, and stay in the L1 cache. Fastest are inputs with a multiple of this length.
	static constexpr size_t kPieceSamples = 12'288;
	// More wouldn't fit into the filter's integers
	static constexpr int kInputBits = 12;
	// Of the span, around the centre: here, mirror images are suppressed by at least 78 dB
	static constexpr double kCleanShare = 0.95;

	RealToIqConverter12Bit();

	// output gets as many numbers as input: I and Q of half as many samples. A carrier has half the amplitude there
	// that it has in the input. This leaves room for clipped signals, whose I goes far beyond the input's peaks:
	// limiting it makes mirror images.
	void Process(std::span<const int16_t> input, int16_t* output);
	// Instead of Process() if nobody needs the result: what comes next is right all the same
	void Skip(std::span<const int16_t> input);
	void Reset();

private:
	void ProcessPiece(const int16_t* before, const int16_t* input, size_t length, int16_t* output);
	void ProcessRest(std::span<const int16_t> input, int16_t* output);

	RealToIqFilter12Bit _filter;
	base::AlignedBuffer<int16_t> _history; // the end of the input before
	base::AlignedBuffer<int16_t> _lanes; // what the filter reads, see ProcessPiece()
	base::AlignedBuffer<int16_t> _rest; // the end of an input that is too short for a piece, with the history
	base::AlignedBuffer<int16_t> _restOutput;
};

} // namespace dsp
