// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "bitstream/CcsdsFrameDecoder.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace modules
{

struct MetopAhrptFrame
{
	static constexpr size_t kBytes = 1024;
	static constexpr size_t kCodewords = 4;
	static constexpr double kSamples = 8 * kBytes * 4 / 3.0; // at the rate of the decoder

	double place = 0; // where it begins, in samples
	size_t pattern = 0; // its place in the puncturing
	bool isGood = false;
	std::array<int, kCodewords> corrected{}; // bytes in each codeword, or CcsdsFrameDecoder::kFailed
	int wrongBits = 0; // on the channel
	int receivedBits = 0;
	std::array<uint8_t, kBytes> bytes{}; // corrected and not randomized, if it is good

	// The pattern of the frame so many frames after one with this pattern
	static constexpr size_t PatternAfter(size_t pattern, uint64_t frames)
	{
		constexpr uint64_t kPeriodBits = 3;
		return (pattern + frames * (8 * kBytes % kPeriodBits)) % kPeriodBits;
	}
};

// Frames in the order of their places. If one was decoded several times, it is there once.
class MetopAhrptFrameRow final
{
public:
	explicit MetopAhrptFrameRow(size_t capacity) { _frames.reserve(capacity); } // the only place that allocates

	// A good one takes the place of failed attempts. If there is no more room, it is left out.
	void Add(const MetopAhrptFrame& frame);
	bool HasGoodFrame(double place) const;
	std::span<const MetopAhrptFrame> Frames() const { return _frames; }
	void Clear() { _frames.clear(); }

	// Calls take(frame) for all frames before this place, and removes them
	template <class Take>
	void TakeBefore(double place, Take&& take)
	{
		const auto end = std::ranges::lower_bound(_frames, place, {}, &MetopAhrptFrame::place);
		std::for_each(_frames.begin(), end, take);
		_frames.erase(_frames.begin(), end);
	}

private:
	std::vector<MetopAhrptFrame> _frames;
};

} // namespace modules
