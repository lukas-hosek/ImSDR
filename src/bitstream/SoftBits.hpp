// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace bitstream
{

// What was received of the two bits into which a convolutional code turns each bit of data: positive for a 0, negative
// for a 1, and the further from 0 the clearer. It is 0 for a bit that wasn't sent, or of which nothing is known.
struct SoftBits
{
	static constexpr int kMost = 511; // on both sides, so that sums over several bits still fit into 16

	std::span<const int16_t> first;
	std::span<const int16_t> second;

	size_t Count() const { return first.size(); }
	SoftBits Part(size_t begin, size_t count) const
	{
		return {first.subspan(begin, count), second.subspan(begin, count)};
	}
};

} // namespace bitstream
