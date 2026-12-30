// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "bitstream/CcsdsFrameDecoder.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "bitstream/SoftBits.hpp"
#include "bitstream/ViterbiDecoder.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bitstream
{

// Decodes frames of CCSDS between two sync markers when bits are missing between them, all at one place. How many is
// known from the distance of the markers, but not where.
class BrokenFrameDecoder final
{
public:
	// maxFrames: from one marker to the other. Only the constructor allocates.
	BrokenFrameDecoder(const ConvolutionalCode& code, size_t codewords, size_t maxFrames);

	// before and after have the same bits, as many as were received from the first marker to the last one, that one
	// included. The timing and the phase of the one are right before the break, and those of the other after it.
	// frameCount: how many were sent.
	void Begin(const SoftBits& before, const SoftBits& after, size_t frameCount);

	// One of the frames, see CcsdsFrameDecoder::Decode(). The soft bits have to be still there.
	CcsdsFrameDecoder::Result Decode(size_t number, std::span<uint8_t> frame);

	// How many of the received bits come before the break, as it was found for the last frame
	size_t BreakPlace() const { return _breakPlace; }

private:
	// Coded bits of what was received on one side of the break
	struct CodedSide
	{
		std::span<const uint8_t> first;
		std::span<const uint8_t> second;
		ptrdiff_t offset = 0; // coded bit i + offset is for the received bit i
		size_t begin = 0; // outside of these coded bits, nothing is known
		size_t end = 0;
	};

	static int Fit(const SoftBits& received, const CodedSide& side, size_t bit);
	size_t FindBreak(const CodedSide& before, const CodedSide& after) const;
	CcsdsFrameDecoder::Result DecodeWithBreak(size_t number, size_t breakPlace, std::span<uint8_t> frame);
	void ShiftDecodedAfter(size_t start);

	ConvolutionalCode _code;
	ViterbiDecoder _viterbi;
	CcsdsFrameDecoder _frameDecoder;

	SoftBits _before;
	SoftBits _after;
	size_t _received = 0; // bits, without the last marker
	size_t _missing = 0; // bits
	size_t _likelyBreak = 0;
	size_t _breakPlace = 0;
	base::AlignedBuffer<uint8_t> _decodedBefore;
	base::AlignedBuffer<uint8_t> _decodedAfter;
	std::array<base::AlignedBuffer<uint8_t>, 2> _firstCoded; // of both sides
	std::array<base::AlignedBuffer<uint8_t>, 2> _secondCoded;
	base::AlignedBuffer<uint8_t> _shifted; // what was decoded after the break, at its places in one frame
	base::AlignedBuffer<int16_t> _firstSoft; // of one frame
	base::AlignedBuffer<int16_t> _secondSoft;
};

} // namespace bitstream
