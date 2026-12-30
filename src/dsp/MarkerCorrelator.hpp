// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <cstddef>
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

	// 0 for a symbol, or for its real or imaginary part, that isn't known
	using Pattern = std::vector<std::complex<float>>;

	// The marker can look like any of the patterns. level: the correlation of a marker in a weak signal, compared with
	// the average of other data.
	MarkerCorrelator(std::span<const Pattern> patterns, float level);

	size_t PatternCount() const { return _patterns.size(); }

	// For each sample the natural logarithm of how much more likely it is that this pattern begins there than any other
	// data. The samples have an average power of 1.
	void Score(std::span<const std::complex<float>> samples, size_t pattern, std::span<float> scores) const;

	// Where a pattern that begins near this sample really begins: -1 to 1 samples from there
	double FindOffset(std::span<const std::complex<float>> samples, size_t pattern, size_t place) const;

private:
	struct Symbol
	{
		size_t offset; // in samples
		float real;
		float imaginary;
	};
	struct Symbols
	{
		std::vector<Symbol> known;
		size_t samples = 0; // from the first one to the last one
		float scale = 0; // gives other data an average power of 1
	};

	float Power(std::span<const std::complex<float>> samples, const Symbols& symbols, size_t place) const;

	std::vector<Symbols> _patterns;
	std::vector<float> _likelihoods; // for evenly spaced correlations
};

} // namespace dsp
