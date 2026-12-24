// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/RealToIqFilter12Bit.hpp"

#include "dsp/FilterDesign.hpp"

#include <array>
#include <cassert>
#include <cmath>
#include <utility>
#include <vector>

namespace dsp
{

using base::Ints8;
using base::Shorts16;

constexpr double kIqStopbandDb = 86;

// The smaller the coefficients are, the finer is their scale, so that all of them use the 16 bits. The sum begins with
// the finest scale, and is shifted down to that of the next group after each one.
struct IqCoefficientGroup
{
	size_t first;
	size_t count; // a multiple of 4
	int scaleBits;
	int coarseBits; // only what is left over at this scale; 0: everything
	int shift;
};
constexpr std::array<IqCoefficientGroup, 4> kIqGroups = {{
	{.first = 0, .count = 4, .scaleBits = 30, .coarseBits = 15, .shift = 10},
	{.first = 16, .count = 40, .scaleBits = 20, .coarseBits = 0, .shift = 2},
	{.first = 4, .count = 12, .scaleBits = 18, .coarseBits = 0, .shift = 3},
	{.first = 0, .count = 4, .scaleBits = 15, .coarseBits = 0, .shift = 0},
}};
// From 12 bits to 16 at half the amplitude
constexpr int kIqGainBits = 3;
constexpr int kIqResultShift = kIqGroups.back().scaleBits - kIqGainBits;

RealToIqFilter12Bit::RealToIqFilter12Bit(double cleanShare) : _factors(kFactors)
{
	const std::vector<float> coefficients = DesignHalfband(cleanShare / 4, kIqStopbandDb);
	assert(coefficients.size() == kCoefficients);
	size_t filled = 0;
	for (const IqCoefficientGroup& group : kIqGroups)
	{
		for (size_t k = group.first; k < group.first + group.count; ++k)
		{
			// Relative to the middle one, which is 0.5
			const double value = 2 * static_cast<double>(coefficients[k]);
			const double coarse = group.coarseBits == 0 ? 0
				: std::ldexp(std::round(std::ldexp(value, group.coarseBits)), -group.coarseBits);
			_factors[filled++] = static_cast<int16_t>(std::lround(std::ldexp(value - coarse, group.scaleBits)));
		}
	}
	assert(filled == kFactors);
}

// The CPU can work on the next sums while it waits for one, so four vectors of them are added up side by side. They are
// written out as a fold, and the groups are known to the compiler: with loops, it runs out of registers.
template <size_t Group, size_t... I>
static void AddGroup(const int16_t* next, const int16_t* previous, const int16_t*& factors,
	std::array<Ints8, sizeof...(I)>& sums, std::index_sequence<I...>)
{
	constexpr IqCoefficientGroup kGroup = kIqGroups[Group];
	constexpr size_t kVector = Shorts16::kSize;
	const int16_t* after = next + (1 + kGroup.first) * kVector;
	const int16_t* before = previous - kGroup.first * kVector;
	const int16_t* const end = factors + kGroup.count;
	do
	{
		// Each vector has two coefficients
		const Shorts16 near = Shorts16::RepeatPair(factors);
		const Shorts16 far = Shorts16::RepeatPair(factors + 2);
		((sums[I] += MultiplyAddPairs(Shorts16::Load(before + I * kVector) + Shorts16::Load(after + I * kVector), near)
			+ MultiplyAddPairs(Shorts16::Load(before + I * kVector - 2 * kVector)
				+ Shorts16::Load(after + I * kVector + 2 * kVector), far)), ...);
		after += 4 * kVector;
		before -= 4 * kVector;
		factors += 4;
	} while (factors != end);
	((sums[I] = sums[I].ShiftDown(kGroup.shift)), ...);
}

void RealToIqFilter12Bit::Process(const int16_t* next, const int16_t* previous, const int16_t* pairs,
	base::Shorts16* results) const
{
	const auto process = [&]<size_t... I>(std::index_sequence<I...> vectors)
	{
		std::array<Ints8, sizeof...(I)> sums;
		const int16_t* factors = _factors.Data();
		AddGroup<0>(next, previous, factors, sums, vectors);
		AddGroup<1>(next, previous, factors, sums, vectors);
		AddGroup<2>(next, previous, factors, sums, vectors);
		AddGroup<3>(next, previous, factors, sums, vectors);
		const Ints8 half(1 << (kIqResultShift - 1));
		((results[I] = JoinSecond((sums[I] + half).ShiftDown(kIqResultShift),
			Shorts16::Load(pairs + I * Shorts16::kSize).ShiftUp(kIqGainBits))), ...);
	};
	process(std::make_index_sequence<kResultVectors>());
}

} // namespace dsp
