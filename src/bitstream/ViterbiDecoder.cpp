// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "bitstream/ViterbiDecoder.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <cassert>
#include <limits>
#include <tuple>

namespace bitstream
{

// The metric of a state that isn't possible. The possible ones are at most 6 bits of data from each other, so they are
// never more than 24 * SoftBits::kMost below the best one.
constexpr int16_t kImpossible = std::numeric_limits<int16_t>::min();
// After so many bits, the best metric is brought back to 0, before it can reach the highest number
constexpr size_t kBitsBetweenLimits = 32;
static_assert(kBitsBetweenLimits * 2 * SoftBits::kMost <= std::numeric_limits<int16_t>::max());

ViterbiDecoder::ViterbiDecoder(const ConvolutionalCode& code, size_t maxBits) : _decisions(maxBits)
{
	assert((code.FirstGenerator() & code.SecondGenerator() & 1) == 1);
	assert((code.FirstGenerator() & code.SecondGenerator()) >> ConvolutionalCode::kMemory == 1);
	const auto fillSigns = [](uint8_t generator, std::array<int16_t, kButterflies>& signs)
	{
		for (size_t state = 0; state < kButterflies; ++state)
		{
			size_t ones = 0;
			for (int age = 1; age <= ConvolutionalCode::kMemory; ++age)
				ones += state >> (age - 1) & generator >> (ConvolutionalCode::kMemory - age) & 1;
			signs[state] = ones % 2 == 0 ? 1 : -1;
		}
	};
	fillSigns(code.FirstGenerator(), _firstSigns);
	fillSigns(code.SecondGenerator(), _secondSigns);
}

int64_t ViterbiDecoder::Decode(const SoftBits& received, const Ends& ends, const KnownBits& known,
	std::span<uint8_t> bits)
{
	const size_t count = received.Count();
	assert(count <= _decisions.Size() && received.second.size() == count && bits.size() == (count + 7) / 8);
	assert(known.mask.empty() || (known.mask.size() >= bits.size() && known.values.size() >= bits.size()));
	_metrics.fill(ends.first == kUnknown ? int16_t{0} : kImpossible);
	if (ends.first != kUnknown)
		_metrics[static_cast<size_t>(ends.first)] = 0;
	const int64_t taken = known.mask.empty() ? FindPaths<false>(received, known) : FindPaths<true>(received, known);
	const size_t last = static_cast<size_t>(
		ends.last == kUnknown ? std::ranges::max_element(_metrics) - _metrics.begin() : ends.last);
	TraceBack(static_cast<int>(last), count, bits);
	return taken + _metrics[last];
}

// A state goes on to twice itself, plus the new bit, and loses its oldest bit. So two old states that differ only in
// the oldest bit go on to the same two new states. Returns what was taken off the metrics.
template <bool kHasKnownBits>
int64_t ViterbiDecoder::FindPaths(const SoftBits& received, const KnownBits& known)
{
	using base::Shorts16;
	constexpr size_t kVectors = kButterflies / Shorts16::kSize;
	const std::array firstSigns = {Shorts16::Load(&_firstSigns[0]), Shorts16::Load(&_firstSigns[Shorts16::kSize])};
	const std::array secondSigns = {Shorts16::Load(&_secondSigns[0]), Shorts16::Load(&_secondSigns[Shorts16::kSize])};
	static_assert(kVectors == firstSigns.size());
	std::array<Shorts16, 2 * kVectors> metrics;
	for (size_t i = 0; i < metrics.size(); ++i)
		metrics[i] = Shorts16::Load(&_metrics[i * Shorts16::kSize]);

	int64_t taken = 0;
	const size_t count = received.Count();
	for (size_t t = 0; t < count; ++t)
	{
		const Shorts16 first(received.first[t]);
		const Shorts16 second(received.second[t]);
		std::array<Shorts16, 2 * kVectors> next;
		uint64_t decisions = 0;
		for (size_t i = 0; i < kVectors; ++i)
		{
			const Shorts16 branch = first.WithSigns(firstSigns[i]) + second.WithSigns(secondSigns[i]);
			const Shorts16 oldest0 = metrics[i];
			const Shorts16 oldest1 = metrics[i + kVectors];
			const Shorts16 from0To0 = AddLimited(oldest0, branch);
			const Shorts16 from1To0 = SubtractLimited(oldest1, branch);
			const Shorts16 from0To1 = SubtractLimited(oldest0, branch);
			const Shorts16 from1To1 = AddLimited(oldest1, branch);
			Shorts16 to0 = Max(from0To0, from1To0);
			Shorts16 to1 = Max(from0To1, from1To1);
			decisions |= static_cast<uint64_t>(TopBits(IsHigher(from1To0, from0To0), IsHigher(from1To1, from0To1)))
				<< (32 * i);
			if constexpr (kHasKnownBits)
			{
				const unsigned place = 7 - t % 8;
				if ((known.mask[t / 8] >> place & 1) != 0)
					((known.values[t / 8] >> place & 1) != 0 ? to0 : to1) = Shorts16(kImpossible);
			}
			std::tie(next[2 * i], next[2 * i + 1]) = Interleave(to0, to1);
		}
		_decisions[t] = decisions;
		metrics = next;
		if (t % kBitsBetweenLimits == kBitsBetweenLimits - 1)
		{
			const int16_t best = Max(Max(metrics[0], metrics[1]), Max(metrics[2], metrics[3])).HighestElement();
			for (Shorts16& metric : metrics)
				metric = SubtractLimited(metric, Shorts16(best));
			taken += best;
		}
	}
	for (size_t i = 0; i < metrics.size(); ++i)
		metrics[i].Store(&_metrics[i * Shorts16::kSize]);
	return taken;
}

void ViterbiDecoder::TraceBack(int state, size_t count, std::span<uint8_t> bits) const
{
	unsigned current = static_cast<unsigned>(state);
	unsigned byte = 0;
	for (size_t t = count; t-- > 0;)
	{
		// The newest bit is the lowest one of the state, and the highest one of its place among the 32 decisions of a
		// pair of vectors
		const unsigned newest = current & 1;
		const unsigned place = (current & 32) | newest << 4 | (current >> 1 & 15);
		byte |= newest << (7 - t % 8);
		if (t % 8 == 0)
		{
			bits[t / 8] = static_cast<uint8_t>(byte);
			byte = 0;
		}
		current = current >> 1 | static_cast<unsigned>(_decisions[t] >> place & 1) << (ConvolutionalCode::kMemory - 1);
	}
}

} // namespace bitstream
