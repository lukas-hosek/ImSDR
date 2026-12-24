// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/RealToIqConverter12Bit.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>

namespace dsp
{

using base::Shorts16;

constexpr size_t kIqReach = RealToIqFilter12Bit::kReach;
constexpr size_t kIqHistory = 2 * kIqReach; // samples

// A piece is cut into 8 parts of the same length, one for each lane of a vector. A vector then has pairs from 8 places,
// and the next one those that follow, so the filter never reads across the border of a cache line.
constexpr size_t kIqLanes = Shorts16::kPairs;
constexpr size_t kIqStep = 8; // so many vectors are made at once
constexpr size_t kLongestIqPart = RealToIqConverter12Bit::kPieceSamples / (2 * kIqLanes); // in pairs
static_assert(kLongestIqPart % kIqStep == 0 && kIqStep % RealToIqFilter12Bit::kResultVectors == 0);
// The first vector of the history gets a neighbour too, though nobody needs it
constexpr size_t kIqLaneVectors = 1 + kIqReach + kLongestIqPart;

RealToIqConverter12Bit::RealToIqConverter12Bit()
	: _filter(kCleanShare), _history(kIqHistory), _lanes(3 * kIqLaneVectors * Shorts16::kSize),
	  _rest(kIqHistory + 2 * kIqLanes * kIqReach), _restOutput(2 * kIqLanes * kIqReach)
{
}

void RealToIqConverter12Bit::Reset() { _history.Clear(); }

// Multiplying by 1, i, -1, -i, ... shifts the spectrum by a quarter of the rate. This makes the even samples real and
// the odd ones imaginary.
static Shorts16 LoadShifted(const int16_t* samples)
{
	alignas(32) static constexpr std::array<int16_t, Shorts16::kSize> kSigns = {
		1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1};
	const Shorts16 values = Shorts16::Load(samples).ShiftDown(16 - RealToIqConverter12Bit::kInputBits);
	return values.WithSigns(Shorts16::Load(kSigns.data()));
}

// before: where the history of the first part begins. That of the others is in the input. length: of a part, in pairs
void RealToIqConverter12Bit::ProcessPiece(const int16_t* before, const int16_t* input, size_t length, int16_t* output)
{
	constexpr auto kVector = static_cast<std::ptrdiff_t>(Shorts16::kSize);
	int16_t* const next = _lanes.Data() + (1 + kIqReach) * Shorts16::kSize;
	int16_t* const previous = next + kIqLaneVectors * Shorts16::kSize;
	int16_t* const pairs = previous + kIqLaneVectors * Shorts16::kSize;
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

		for (size_t k = 0; k < kIqStep; k += RealToIqFilter12Bit::kResultVectors)
		{
			// Every result is at the place of an odd sample, in the middle of the filter
			const std::ptrdiff_t middle =
				kVector * (static_cast<std::ptrdiff_t>(i + k) - std::ptrdiff_t{RealToIqFilter12Bit::kCoefficients});
			_filter.Process(next + middle, previous + middle, pairs + middle, &vectors[k]);
		}
		TransposePairs(vectors);
		for (size_t lane = 0; lane < kIqLanes; ++lane)
			vectors[lane].Store(output + 2 * (lane * length + i));
	}
}

// Pads it with zeros to a length that can be cut into parts. They are so short that their history begins before the
// input, so it has to be in front of it.
void RealToIqConverter12Bit::ProcessRest(std::span<const int16_t> input, int16_t* output)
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

void RealToIqConverter12Bit::Process(std::span<const int16_t> input, int16_t* output)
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

void RealToIqConverter12Bit::Skip(std::span<const int16_t> input)
{
	const size_t kept = kIqHistory - std::min(input.size(), kIqHistory);
	std::copy_n(_history.Data() + kIqHistory - kept, kept, _history.Data());
	std::ranges::copy(input.last(kIqHistory - kept), _history.Data() + kept);
}

} // namespace dsp
