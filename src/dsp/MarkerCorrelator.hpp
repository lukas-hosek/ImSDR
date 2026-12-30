// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace dsp
{

// Finds a row of symbols that is known beforehand, such as the marker with which every frame begins, in a signal that
// has two samples for each symbol. The phase of the signal doesn't matter.
class MarkerCorrelator final
{
public:
	static constexpr size_t kSamplesPerSymbol = 2;

	// Each part of a symbol is 1 or -1, or 0 if it isn't known
	using Pattern = std::vector<std::complex<float>>;

	// The marker can look like any of the patterns. level: the correlation of a marker in a weak signal, compared with
	// the average of other data.
	MarkerCorrelator(std::span<const Pattern> patterns, float level);

	size_t PatternCount() const { return _patterns.size(); }

	// For each pattern and each sample the natural logarithm of how much more likely it is that the pattern begins there
	// than any other data, exact to about 0.1. All those of the first pattern come first. The samples have an average
	// power of 1.
	void Score(std::span<const std::complex<float>> samples, std::span<float> scores);

	// Where a pattern that begins near this sample really begins: -1 to 1 samples from there
	double FindOffset(std::span<const std::complex<float>> samples, size_t pattern, size_t place) const;

private:
	struct Symbol
	{
		size_t offset; // in samples
		float real;
		float imaginary;
	};
	// What is added up at every place: where it lies in _sources for the first place of a piece. Sorted by what is done
	// with it, so that each sum can stay in its register.
	struct Terms
	{
		std::vector<size_t> added;
		std::vector<size_t> subtracted;
	};
	struct Symbols
	{
		std::vector<Symbol> known;
		// The correlation is the sum of the terms, plus i times that of the turned ones. Those of symbols of which only
		// one part is known count half.
		Terms whole;
		Terms turned;
		Terms halves;
		Terms turnedHalves;
		size_t samples = 0; // from the first one to the last one
		float scale = 0; // gives other data an average power of 1
	};

	size_t PlaceOf(size_t kind, size_t offset) const { return 2 * (kind * _rowPlaces + offset); }
	void SortTerms(Symbols& symbols, const Pattern& pattern) const;
	void PrepareSources(std::span<const std::complex<float>> samples);
	void ScorePiece(const Symbols& symbols, float* scores) const;
	float Power(std::span<const std::complex<float>> samples, const Symbols& symbols, size_t place) const;

	std::vector<Symbols> _patterns;
	float _level;
	float _sampleLevel; // of the integers, for a sample of 1
	size_t _rowPlaces = 0; // of each kind of sources
	base::AlignedBuffer<int16_t, base::kPageSize> _sources; // the samples of a piece, and their sums in pairs
};

} // namespace dsp
