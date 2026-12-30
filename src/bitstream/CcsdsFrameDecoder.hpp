// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "bitstream/Randomizer.hpp"
#include "bitstream/ReedSolomon.hpp"
#include "bitstream/SoftBits.hpp"
#include "bitstream/ViterbiDecoder.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bitstream
{

// Decodes single frames of CCSDS, each between two sync markers that were found before: a marker, and codewords of
// Reed-Solomon that are interleaved byte by byte and randomized, all of it in a convolutional code. This is what AHRPT,
// LRPT and HRIT have in common.
class CcsdsFrameDecoder final
{
public:
	static constexpr std::array<uint8_t, 4> kMarker = {0x1a, 0xcf, 0xfc, 0x1d};
	static constexpr size_t kMarkerBytes = kMarker.size();
	static constexpr size_t kMarkerBits = 8 * kMarkerBytes;
	static constexpr size_t kMostCodewords = 8;
	static constexpr int kFailed = -1;

	// Bytes in a row of a frame
	struct ByteRange
	{
		size_t first = 0;
		size_t count = 0;
	};

	struct Result
	{
		bool isGood = false; // the frame is one that was sent
		// Bytes in each codeword, or kFailed
		std::array<int, kMostCodewords> corrected;
		// Of the bits on the channel. If the frame isn't good, compared with the most likely one, which is a little too
		// few. Both are 0 if the markers weren't there.
		int wrongBits = 0;
		int receivedBits = 0;
	};

	CcsdsFrameDecoder(const ConvolutionalCode& code, size_t codewords); // the only place that allocates

	size_t FrameBytes() const { return kMarker.size() + _codewords * ReedSolomon::kCodewordBytes; }
	size_t FrameBits() const { return 8 * FrameBytes(); }

	// received: the bits of the frame, and of the marker after it. None that was sent may be 0, unless it is missing.
	// missing: the bytes of which that is so. frame: corrected and not randomized, if it is good.
	Result Decode(const SoftBits& received, const ByteRange& missing, std::span<uint8_t> frame);

	// Only corrects the bytes of a frame that is still randomized, and removes the randomizer. Returns whether all
	// codewords are right, which doesn't prove yet that the frame was sent.
	bool Correct(std::span<uint8_t> frame, const ByteRange& missing);

	// The coded bits of a frame that isn't randomized, and then those of the marker after it
	void Encode(std::span<const uint8_t> frame, std::span<uint8_t> first, std::span<uint8_t> second);

	// The frame for which, between the markers, the same bytes would be sent, but each so many places later, the last
	// ones first, and perhaps inverted. Its codewords are right too, as those of Reed-Solomon and the randomizer stay
	// valid when they are rotated or inverted.
	void Rotate(std::span<const uint8_t> frame, size_t bytes, bool isInverted, std::span<uint8_t> rotated);

private:
	struct Comparison
	{
		int64_t fit = 0; // the sum of the soft bits, negative where they contradict the coded ones
		int64_t strength = 0; // the same, if none did
		int wrongBits = 0;
		int receivedBits = 0;
	};

	bool HasMarkers(const SoftBits& received) const;
	int CorrectCodeword(std::span<uint8_t> frame, size_t number, const ByteRange& missing) const;
	void SetSent(std::span<const uint8_t> frame);
	Comparison Compare(const SoftBits& received);
	bool IsPeriodic() const;

	ConvolutionalCode _code;
	size_t _codewords;
	// The marker's coded bits, and how many are sent of those that don't depend on the bits before it
	std::array<uint8_t, kMarker.size()> _firstMarker;
	std::array<uint8_t, kMarker.size()> _secondMarker;
	size_t _completeMarker;
	ViterbiDecoder _viterbi;
	ReedSolomon _reedSolomon;
	Randomizer _randomizer;

	// The bytes of a frame as they were sent, and of the marker after it. The first bits of that one are decoded too.
	base::AlignedBuffer<uint8_t> _sent;
	base::AlignedBuffer<uint8_t> _isKnown; // all ones for each of them that is certain
	base::AlignedBuffer<uint8_t> _firstCoded;
	base::AlignedBuffer<uint8_t> _secondCoded;
};

} // namespace bitstream
