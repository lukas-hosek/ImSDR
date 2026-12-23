// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/RealToIqConverter.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <vector>

namespace dsp
{

using base::Ints8;
using base::Shorts16;

constexpr double kIqStopbandDb = 86;
constexpr size_t kIqCoefficients = 56;
// So many pairs of an even and an odd sample before a result count for it
constexpr size_t kIqReach = 2 * kIqCoefficients;
constexpr size_t kIqHistory = 2 * kIqReach; // samples

// A piece is cut into 8 parts of the same length, one for each lane of a vector. A vector then has pairs from 8 places,
// and the next one those that follow, so the filter never reads across the border of a cache line.
constexpr size_t kIqLanes = Shorts16::kPairs;
constexpr size_t kIqStep = 8; // so many vectors are made at once
constexpr size_t kLongestIqPart = RealToIqConverter::kPieceSamples / (2 * kIqLanes); // in pairs
static_assert(kLongestIqPart % kIqStep == 0);

// The samples of the filter, as vectors: each one with the one after it, each one with the one before it, and the pairs
// as they came. If a load has the same lowest 12 bits in its address as a store shortly before, the CPU takes them for
// the same place, and waits. The distances between the three keep them apart.
constexpr size_t kVectorsPerPage = 4096 / sizeof(Shorts16);
constexpr size_t kIqLaneDistance =
	(kIqReach + kLongestIqPart + kVectorsPerPage - 1) / kVectorsPerPage * kVectorsPerPage + kVectorsPerPage / 4;

// The smaller the coefficients are, the finer is their scale, so that all of them use the 16 bits. The sum begins with
// the finest scale, and is shifted down to that of the next group after each one.
struct IqCoefficientGroup
{
	size_t first;
	size_t count; // a multiple of 4
	int scaleBits;
	int coarseBits; // only what this scale leaves over; 0: everything
	int shift;
};
constexpr std::array<IqCoefficientGroup, 4> kIqGroups = {{
	{.first = 0, .count = 4, .scaleBits = 30, .coarseBits = 15, .shift = 10},
	{.first = 16, .count = 40, .scaleBits = 20, .coarseBits = 0, .shift = 2},
	{.first = 4, .count = 12, .scaleBits = 18, .coarseBits = 0, .shift = 3},
	{.first = 0, .count = 4, .scaleBits = 15, .coarseBits = 0, .shift = 0},
}};
constexpr size_t kIqFactors = 60;
// The input loses its lowest 4 bits, and the result has half its amplitude
constexpr int kIqGainBits = 16 - RealToIqConverter::kInputBits - 1;
constexpr int kIqResultShift = kIqGroups.back().scaleBits - kIqGainBits;

RealToIqConverter::RealToIqConverter()
	: _factors(kIqFactors), _history(kIqHistory), _lanes(3 * kIqLaneDistance * Shorts16::kSize),
	  _rest(kIqHistory + 2 * kIqLanes * kIqReach), _restOutput(2 * kIqLanes * kIqReach)
{
	PrepareCoefficients();
}

void RealToIqConverter::PrepareCoefficients()
{
	const std::vector<float> coefficients = DesignHalfband(kCleanShare / 4, kIqStopbandDb);
	assert(coefficients.size() == kIqCoefficients);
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
	assert(filled == kIqFactors);
}

static_assert(kIqReach + 1 + kLongestIqPart <= kIqLaneDistance);

void RealToIqConverter::Reset() { _history.Clear(); }

// Multiplying by 1, i, -1, -i, ... shifts the spectrum by a quarter of the rate. This makes the even samples real and
// the odd ones imaginary.
static Shorts16 LoadShifted(const int16_t* samples)
{
	alignas(32) static constexpr std::array<int16_t, Shorts16::kSize> kSigns = {
		1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1};
	const Shorts16 values = Shorts16::Load(samples).ShiftDown(16 - RealToIqConverter::kInputBits);
	return values.WithSigns(Shorts16::Load(kSigns.data()));
}

// Four vectors of results, so that the CPU doesn't wait for one sum while it could work on the next
using IqSums = std::array<Ints8, 4>;

// The filter's middle coefficient takes only the odd samples, and all others that aren't zero only the even ones. next
// and previous are where those of the two largest coefficients begin.
static IqSums FilterEven(const int16_t* next, const int16_t* previous, const int16_t* factors)
{
	IqSums sums;
	for (const IqCoefficientGroup& group : kIqGroups)
	{
		const int16_t* after = next + group.first * Shorts16::kSize;
		const int16_t* before = previous - group.first * Shorts16::kSize;
		const int16_t* const end = factors + group.count;
		do
		{
			// One vector has two coefficients
			const Shorts16 first = Shorts16::RepeatPair(factors);
			const Shorts16 second = Shorts16::RepeatPair(factors + 2);
			for (size_t i = 0; i < sums.size(); ++i)
			{
				const int16_t* const a = after + i * Shorts16::kSize;
				const int16_t* const b = before + i * Shorts16::kSize;
				const Shorts16 near = Shorts16::Load(b) + Shorts16::Load(a);
				const Shorts16 far = Shorts16::Load(b - 2 * Shorts16::kSize) + Shorts16::Load(a + 2 * Shorts16::kSize);
				sums[i] += MultiplyAddPairs(near, first) + MultiplyAddPairs(far, second);
			}
			after += 4 * Shorts16::kSize;
			before -= 4 * Shorts16::kSize;
			factors += 4;
		} while (factors != end);
		for (Ints8& sum : sums)
			sum = sum.ShiftDown(group.shift);
	}
	return sums;
}

// before: where the history of the first part begins. That of the others is in the input. length: of a part, in pairs
void RealToIqConverter::ProcessPiece(const int16_t* before, const int16_t* input, size_t length, int16_t* output)
{
	constexpr auto kVector = static_cast<std::ptrdiff_t>(Shorts16::kSize);
	// The first vector gets a neighbour too, though nobody needs it
	int16_t* const next = _lanes.Data() + (kIqReach + 1) * Shorts16::kSize;
	int16_t* const previous = next + kIqLaneDistance * Shorts16::kSize;
	int16_t* const pairs = previous + kIqLaneDistance * Shorts16::kSize;
	Shorts16 last;
	const auto addToLanes = [&](std::array<Shorts16, kIqStep>& vectors, std::ptrdiff_t place)
	{
		TransposePairs(vectors);
		for (const Shorts16 vector : vectors)
		{
			JoinFirst(last, vector).Store(next + (place - 1) * kVector);
			JoinFirst(vector, last).Store(previous + place * kVector);
			vector.Store(pairs + place * kVector);
			last = vector;
			++place;
		}
	};

	std::array<Shorts16, kIqStep> vectors;
	for (size_t i = 0; i < kIqReach; i += kIqStep)
	{
		vectors[0] = LoadShifted(before + 2 * i);
		for (size_t lane = 1; lane < kIqLanes; ++lane)
			vectors[lane] = LoadShifted(input + 2 * (lane * length + i) - kIqHistory);
		addToLanes(vectors, static_cast<std::ptrdiff_t>(i) - std::ptrdiff_t{kIqReach});
	}

	for (size_t i = 0; i < length; i += kIqStep)
	{
		for (size_t lane = 0; lane < kIqLanes; ++lane)
			vectors[lane] = LoadShifted(input + 2 * (lane * length + i));
		addToLanes(vectors, static_cast<std::ptrdiff_t>(i));

		for (size_t k = 0; k < kIqStep; k += IqSums().size())
		{
			// Every result is at the place of an odd sample, in the middle of the filter
			const std::ptrdiff_t middle =
				kVector * (static_cast<std::ptrdiff_t>(i + k) - std::ptrdiff_t{kIqCoefficients});
			const IqSums sums = FilterEven(next + middle + kVector, previous + middle, _factors.Data());
			for (size_t j = 0; j < sums.size(); ++j)
			{
				const Ints8 real = (sums[j] + Ints8(1 << (kIqResultShift - 1))).ShiftDown(kIqResultShift);
				const Shorts16 imaginary = Shorts16::Load(pairs + middle + j * Shorts16::kSize).ShiftUp(kIqGainBits);
				vectors[k + j] = JoinSecond(real, imaginary);
			}
		}
		TransposePairs(vectors);
		for (size_t lane = 0; lane < kIqLanes; ++lane)
			vectors[lane].Store(output + 2 * (lane * length + i));
	}
}

// Pads it with zeros to a length that can be cut into parts. They are so short that their history begins before the
// input, so it has to be in front of it.
void RealToIqConverter::ProcessRest(std::span<const int16_t> input, int16_t* output)
{
	constexpr size_t kShortestPiece = 2 * kIqLanes * kIqStep;
	const size_t padded = (input.size() + kShortestPiece - 1) / kShortestPiece * kShortestPiece;
	int16_t* const start = _rest.Data() + kIqHistory;
	std::ranges::copy(_history.Span(), _rest.Data());
	std::ranges::copy(input, start);
	std::fill(start + input.size(), start + padded, int16_t{0});
	ProcessPiece(_rest.Data(), start, padded / (2 * kIqLanes), _restOutput.Data());
	std::copy_n(_restOutput.Data(), input.size(), output);
}

void RealToIqConverter::Process(std::span<const int16_t> input, int16_t* output)
{
	assert(input.size() % kInputStep == 0);
	// The history of all parts but the first is in the input only if they aren't shorter than it
	constexpr size_t kShortest = 2 * kIqLanes * kIqReach;
	while (!input.empty())
	{
		size_t count = input.size();
		if (count < kShortest)
			ProcessRest(input, output);
		else
		{
			const size_t length = std::min(count / (2 * kIqLanes * kIqStep) * kIqStep, kLongestIqPart);
			ProcessPiece(_history.Data(), input.data(), length, output);
			count = 2 * kIqLanes * length;
		}
		Skip(input.first(count));
		input = input.subspan(count);
		output += count;
	}
}

void RealToIqConverter::Skip(std::span<const int16_t> input)
{
	const size_t kept = kIqHistory - std::min(input.size(), kIqHistory);
	std::copy_n(_history.Data() + kIqHistory - kept, kept, _history.Data());
	std::ranges::copy(input.last(kIqHistory - kept), _history.Data() + kept);
}

} // namespace dsp
