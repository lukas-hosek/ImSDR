// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace dsp
{

// Makes symbols of a signal that has two samples for each of them, with a filter that it learns from the signal itself.
// The filter makes up for a frequency response that isn't flat, such as at the edges of a narrow span.
class SymbolEqualizer final
{
public:
	static constexpr size_t kSamplesPerSymbol = 2;

	// reach: how many symbols on each side of one the filter has
	explicit SymbolEqualizer(size_t reach);

	// The filter lets everything pass unchanged, and nothing is learned yet
	void Reset();

	// The first sample is in the middle of the first symbol. Beyond the ends, there is silence.
	void Equalize(std::span<const std::complex<float>> samples, std::span<std::complex<float>> symbols) const;

	// Learning by least squares, from any number of signals. After AddSamples() for each of them, there can be several
	// rounds of AddSymbols() for all, and Learn(): the symbols are what was decided after equalizing the signal, and
	// better decisions give a better filter.
	void AddSamples(std::span<const std::complex<float>> samples);
	void AddSymbols(std::span<const std::complex<float>> samples, std::span<const std::complex<float>> symbols);
	void Learn();

private:
	size_t LearningCount(size_t samples) const;
	std::complex<float> EqualizeAtEdge(std::span<const std::complex<float>> samples, size_t symbol) const;
	std::complex<double>& Covariance(size_t row, size_t column) { return _covariance[row * _length + column]; }
	void SetCoefficients(std::span<const std::complex<double>> coefficients);

	size_t _length;
	// The filter, from the first sample on. Each part is there twice in a row, and zeros fill up the last vector.
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	// Of the filter's samples with each other, and with the symbol. Only the upper half.
	std::vector<std::complex<double>> _covariance;
	std::vector<std::complex<double>> _correlation;
	std::vector<std::complex<double>> _triangle; // working space
	std::vector<std::complex<double>> _solution;
};

} // namespace dsp
