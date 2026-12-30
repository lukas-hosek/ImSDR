// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "bitstream/SoftBits.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bitstream
{

// Finds the bits whose coded form fits best to what was received
class ViterbiDecoder final
{
public:
	static constexpr int kUnknown = -1;

	// The states of the encoder: its last 6 bits, the newest lowest
	struct Ends
	{
		int first = kUnknown; // before the first bit
		int last = kUnknown; // after the last one
	};

	// Bits that are certain beforehand, packed like the result. Both are empty if there are none.
	struct KnownBits
	{
		std::span<const uint8_t> mask; // 1 for a bit that is known
		std::span<const uint8_t> values; // may be the memory that gets the result
	};

	// Both generators have to use the newest and the oldest bit, as all the usual ones do
	ViterbiDecoder(const ConvolutionalCode& code, size_t maxBits);

	// Writes a bit for each pair of soft bits, packed with the first one highest. Returns how well they fit: the sum of
	// all soft bits, each counted as negative if it contradicts the result.
	int64_t Decode(const SoftBits& received, const Ends& ends, const KnownBits& known, std::span<uint8_t> bits);

private:
	static constexpr size_t kButterflies = ConvolutionalCode::kStateCount / 2;

	template <bool kHasKnownBits>
	int64_t FindPaths(const SoftBits& received, const KnownBits& known);
	unsigned StateBefore(unsigned state, size_t bit) const;
	unsigned TraceBytes(unsigned state, size_t first, size_t end, std::span<uint8_t> bits) const;
	void TraceBack(unsigned state, size_t count, std::span<uint8_t> bits) const;

	// For the older state with the oldest bit 0 and a new bit 0: 1 if the coded bit is a 0, and otherwise -1. The other
	// three branches of a butterfly have the same or the opposite sign.
	std::array<int16_t, kButterflies> _firstSigns;
	std::array<int16_t, kButterflies> _secondSigns;
	std::array<int16_t, ConvolutionalCode::kStateCount> _metrics;
	base::AlignedBuffer<uint64_t> _decisions; // for every bit and state: whether the oldest bit of the best path is a 1
};

} // namespace bitstream
