// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/MarkerCorrelator.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <numbers>

namespace dsp
{

using base::Float8;
using base::Shorts16;

// The places that are scored at once: their samples and sums stay in the L1 cache
constexpr size_t kPiecePlaces = 1024;
constexpr size_t kVectorsAtOnce = 4;
// In a signal with an average power of 1, only a short burst has parts of a sample or a correlation that are higher
constexpr float kMostSample = 5;
constexpr float kMostCorrelation = 16;
// The kinds of sources: x[n] + i^kind * x[n + 1 symbol], and then the samples themselves
constexpr size_t kPairKinds = 4;
constexpr size_t kSourceKinds = kPairKinds + 1;

// The logarithm of the modified Bessel function of the first kind and of order 0, without the part that grows evenly,
// for 7 * x. It is a polynomial of 1 / (1 + x), fitted for x up to 16, and exact to 0.006.
static Float8 LogBesselI0Rest(Float8 x)
{
	const Float8 variable = Reciprocal(x + Float8(1));
	Float8 sum(-47.3947f);
	for (const float next : {161.87233f, -214.82307f, 145.55165f, -54.365225f, 13.031101f, -3.87737f})
		sum = MultiplyAdd(sum, variable, Float8(next));
	return sum;
}

MarkerCorrelator::MarkerCorrelator(std::span<const Pattern> patterns, float level) : _level(level)
{
	size_t mostSymbols = 0;
	for (const Pattern& pattern : patterns)
	{
		Symbols& symbols = _patterns.emplace_back();
		float power = 0;
		for (size_t i = 0; i < pattern.size(); ++i)
		{
			if (pattern[i] == std::complex<float>())
				continue;
			symbols.known.push_back({i * kSamplesPerSymbol, pattern[i].real(), pattern[i].imag()});
			power += std::norm(pattern[i]);
		}
		symbols.samples = symbols.known.back().offset + 1;
		symbols.scale = 1 / std::sqrt(power);
		mostSymbols = std::max(mostSymbols, symbols.known.size());
		_rowPlaces = std::max(_rowPlaces, symbols.samples);
	}
	// No sum may go beyond 16 bits. They are twice as large as the correlation, for the symbols that count half.
	_sampleLevel = 32'767 / (2 * static_cast<float>(mostSymbols) * kMostSample);
	_rowPlaces = (_rowPlaces + kPiecePlaces + 2 * Float8::kSize) / Float8::kSize * Float8::kSize;
	_sources.Reset(PlaceOf(kSourceKinds, 0));
	for (size_t i = 0; i < patterns.size(); ++i)
		SortTerms(_patterns[i], patterns[i]);
}

// A sample times the conjugate of a symbol with both parts, turned by an eighth of a turn, which doesn't matter for the
// power, is the sample turned by a multiple of a quarter turn. So nothing has to be multiplied. Two such symbols in a
// row share their sum with those of the other patterns.
void MarkerCorrelator::SortTerms(Symbols& symbols, const Pattern& pattern) const
{
	const auto isWhole = [&](size_t symbol)
	{
		return symbol < pattern.size() && pattern[symbol].real() != 0 && pattern[symbol].imag() != 0;
	};
	const auto quartersOf = [&](size_t symbol)
	{
		const bool isRight = pattern[symbol].real() > 0;
		const bool isUpper = pattern[symbol].imag() > 0;
		return isRight ? (isUpper ? 0u : 1u) : (isUpper ? 3u : 2u);
	};
	const auto add = [](Terms& terms, bool isSubtracted, size_t source)
	{
		(isSubtracted ? terms.subtracted : terms.added).push_back(source);
	};
	for (size_t i = 0; i < pattern.size(); ++i)
	{
		const size_t offset = i * kSamplesPerSymbol;
		if (isWhole(i))
		{
			const unsigned int quarters = quartersOf(i);
			const bool isPair = isWhole(i + 1);
			const size_t kind = isPair ? (quartersOf(i + 1) - quarters) % 4 : kPairKinds;
			add(quarters % 2 == 0 ? symbols.whole : symbols.turned, quarters >= 2, PlaceOf(kind, offset));
			i += isPair ? 1 : 0;
		}
		else if (pattern[i] != std::complex<float>())
		{
			// The conjugate times 1 + i has two parts, each of them 1 or -1
			const std::complex<float> factor = std::conj(pattern[i]) * std::complex<float>(1, 1);
			add(symbols.halves, factor.real() < 0, PlaceOf(kPairKinds, offset));
			add(symbols.turnedHalves, factor.imag() < 0, PlaceOf(kPairKinds, offset));
		}
	}
}

// In noise of the power 1, a marker of this level has a correlation with the distribution of Rice, and other data one
// with that of Rayleigh. The logarithm of their ratio is ln I0(2 * level * correlation) - level^2.
void MarkerCorrelator::Score(std::span<const std::complex<float>> samples, std::span<float> scores)
{
	assert(scores.size() == samples.size() * _patterns.size());
	for (size_t first = 0; first < samples.size(); first += kPiecePlaces)
	{
		PrepareSources(samples.subspan(first));
		const size_t count = std::min(kPiecePlaces, samples.size() - first);
		for (size_t pattern = 0; pattern < _patterns.size(); ++pattern)
		{
			float* const results = &scores[pattern * samples.size() + first];
			if (count == kPiecePlaces)
			{
				ScorePiece(_patterns[pattern], results);
				continue;
			}
			std::array<float, kPiecePlaces> piece;
			ScorePiece(_patterns[pattern], piece.data());
			std::copy_n(piece.begin(), count, results);
		}
	}
	for (size_t pattern = 0; pattern < _patterns.size(); ++pattern)
	{
		// The pattern would go on beyond the end
		const size_t beyond = std::min(samples.size(), _patterns[pattern].samples - 1);
		std::ranges::fill(scores.subspan((pattern + 1) * samples.size() - beyond, beyond), -_level * _level);
	}
}

// From the first samples of these. Beyond the end, there are zeros.
void MarkerCorrelator::PrepareSources(std::span<const std::complex<float>> samples)
{
	const Float8 level(_sampleLevel);
	const Float8 most(_sampleLevel * kMostSample);
	const auto convert = [&](const std::complex<float>* source, int16_t* destination)
	{
		Max(Min(Float8::Load(source) * level, most), Float8() - most).Store(destination);
	};
	int16_t* const single = &_sources[PlaceOf(kPairKinds, 0)];
	const size_t count = std::min(_rowPlaces, samples.size());
	size_t i = 0;
	for (; i + Float8::kComplexSize <= count; i += Float8::kComplexSize)
		convert(&samples[i], single + 2 * i);
	if (i < _rowPlaces)
	{
		std::array<std::complex<float>, Float8::kComplexSize> rest{};
		std::copy_n(samples.begin() + static_cast<ptrdiff_t>(i), count - i, rest.begin());
		convert(rest.data(), single + 2 * i);
		std::fill(single + 2 * (i + rest.size()), single + 2 * _rowPlaces, int16_t{0});
	}
	for (size_t place = 0; place + 2 * Shorts16::kPairs <= _rowPlaces; place += Shorts16::kPairs)
	{
		const Shorts16 first = Shorts16::Load(single + 2 * place);
		const Shorts16 second = Shorts16::Load(single + 2 * (place + kSamplesPerSymbol));
		const Shorts16 turned = TimesI(second);
		(first + second).Store(&_sources[PlaceOf(0, place)]);
		(first + turned).Store(&_sources[PlaceOf(1, place)]);
		(first - second).Store(&_sources[PlaceOf(2, place)]);
		(first - turned).Store(&_sources[PlaceOf(3, place)]);
	}
}

void MarkerCorrelator::ScorePiece(const Symbols& symbols, float* scores) const
{
	using Sums = std::array<Shorts16, kVectorsAtOnce>;
	const float argumentScale = std::numbers::sqrt2_v<float> * _level * symbols.scale / (7 * _sampleLevel);
	const Float8 toSquares(argumentScale * argumentScale);
	const float mostArgument = 2 * _level * kMostCorrelation / 7;
	const Float8 mostSquare(mostArgument * mostArgument);
	const Float8 least(-_level * _level);
	const bool hasHalves = !symbols.halves.added.empty() || !symbols.halves.subtracted.empty();
	for (size_t i = 0; i < kPiecePlaces; i += kVectorsAtOnce * Shorts16::kPairs)
	{
		const int16_t* const sources = &_sources[2 * i];
		const auto addTerms = [sources](Sums sums, const Terms& terms)
		{
			for (const size_t source : terms.added)
			{
				for (size_t vector = 0; vector < sums.size(); ++vector)
					sums[vector] = sums[vector] + Shorts16::Load(sources + source + vector * Shorts16::kSize);
			}
			for (const size_t source : terms.subtracted)
			{
				for (size_t vector = 0; vector < sums.size(); ++vector)
					sums[vector] = sums[vector] - Shorts16::Load(sources + source + vector * Shorts16::kSize);
			}
			return sums;
		};
		Sums sums = addTerms({}, symbols.whole);
		Sums turned = addTerms({}, symbols.turned);
		for (size_t vector = 0; vector < sums.size(); ++vector)
		{
			sums[vector] = sums[vector].ShiftUp(1);
			turned[vector] = turned[vector].ShiftUp(1);
		}
		if (hasHalves)
		{
			sums = addTerms(sums, symbols.halves);
			turned = addTerms(turned, symbols.turnedHalves);
		}
		for (size_t vector = 0; vector < sums.size(); ++vector)
		{
			const Shorts16 sum = sums[vector] + TimesI(turned[vector]);
			// Of the argument of the Bessel function, divided by 7. Not 0, whose inverse is infinite.
			const Float8 square = Max(Min(ToFloats(MultiplyAddPairs(sum, sum)) * toSquares, mostSquare), Float8(1e-6f));
			const Float8 argument = square * InverseSqrt(square);
			MultiplyAdd(argument, Float8(7), LogBesselI0Rest(argument) + least)
				.Store(scores + i + vector * Shorts16::kPairs);
		}
	}
}

float MarkerCorrelator::Power(std::span<const std::complex<float>> samples, const Symbols& symbols, size_t place) const
{
	if (place + symbols.samples > samples.size())
		return 0;
	std::complex<float> sum;
	for (const Symbol& symbol : symbols.known)
		sum += samples[place + symbol.offset] * std::complex<float>(symbol.real, -symbol.imaginary);
	return std::norm(sum) * symbols.scale * symbols.scale;
}

// By a parabola through the powers there and beside it
double MarkerCorrelator::FindOffset(std::span<const std::complex<float>> samples, size_t pattern, size_t place) const
{
	assert(place > 0);
	const Symbols& symbols = _patterns[pattern];
	const double before = Power(samples, symbols, place - 1);
	const double there = Power(samples, symbols, place);
	const double after = Power(samples, symbols, place + 1);
	const double curve = std::min(before - 2 * there + after, -1e-9);
	return std::clamp((before - after) / 2 / curve, -1.0, 1.0);
}

} // namespace dsp
