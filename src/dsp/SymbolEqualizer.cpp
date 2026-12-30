// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/SymbolEqualizer.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>

namespace dsp
{

using base::Float8;

// It learns from every fourth symbol. They are enough, and neighbours have much in common.
constexpr size_t kLearningStep = 4 * SymbolEqualizer::kSamplesPerSymbol;
// Added to the covariance, as a part of the average power: noise that keeps the filter small where there is no signal
constexpr double kLoading = 1e-3;
// Adding up many numbers in single precision would get inexact
constexpr size_t kSymbolsAtOnce = 256;

SymbolEqualizer::SymbolEqualizer(size_t reach)
	: _length(2 * reach * kSamplesPerSymbol + 1),
	  _real(2 * ((_length + Float8::kComplexSize - 1) / Float8::kComplexSize * Float8::kComplexSize)),
	  _imaginary(_real.Size()), _covariance(_length * _length), _correlation(_length), _triangle(_length * _length),
	  _solution(_length)
{
	Reset();
}

void SymbolEqualizer::Reset()
{
	std::ranges::fill(_solution, 0.0);
	_solution[_length / 2] = 1;
	SetCoefficients(_solution);
	std::ranges::fill(_covariance, 0.0);
	std::ranges::fill(_correlation, 0.0);
}

void SymbolEqualizer::SetCoefficients(std::span<const std::complex<double>> coefficients)
{
	for (size_t i = 0; i < _length; ++i)
	{
		std::fill_n(&_real[2 * i], 2, static_cast<float>(coefficients[i].real()));
		std::fill_n(&_imaginary[2 * i], 2, static_cast<float>(coefficients[i].imag()));
	}
}

void SymbolEqualizer::Equalize(std::span<const std::complex<float>> samples,
	std::span<std::complex<float>> symbols) const
{
	assert(samples.size() == symbols.size() * kSamplesPerSymbol);
	const size_t reach = _length / 2; // in samples
	const size_t loaded = _real.Size() / 2;
	const size_t first = std::min((reach + 1) / kSamplesPerSymbol, symbols.size());
	size_t i = 0;
	for (; i < first; ++i)
		symbols[i] = EqualizeAtEdge(samples, i);
	constexpr size_t kAtOnce = Float8::kComplexSize;
	for (; (i + kAtOnce - 1) * kSamplesPerSymbol - reach + loaded <= samples.size(); i += kAtOnce)
	{
		std::array<Float8, kAtOnce> reals;
		std::array<Float8, kAtOnce> imaginaries;
		for (size_t n = 0; n < kAtOnce; ++n)
		{
			const std::complex<float>* const source = &samples[(i + n) * kSamplesPerSymbol - reach];
			Float8 real;
			Float8 imaginary;
			for (size_t k = 0; k < loaded; k += Float8::kComplexSize)
			{
				const Float8 values = Float8::Load(source + k);
				real = MultiplyAdd(values, Float8::Load(&_real[2 * k]), real);
				imaginary = MultiplyAdd(values, Float8::Load(&_imaginary[2 * k]), imaginary);
			}
			reals[n] = real;
			imaginaries[n] = imaginary;
		}
		AddTimesI(ComplexSums(reals[0], reals[1], reals[2], reals[3]),
			ComplexSums(imaginaries[0], imaginaries[1], imaginaries[2], imaginaries[3])).Store(&symbols[i]);
	}
	for (; i < symbols.size(); ++i)
		symbols[i] = EqualizeAtEdge(samples, i);
}

std::complex<float> SymbolEqualizer::EqualizeAtEdge(std::span<const std::complex<float>> samples, size_t symbol) const
{
	std::complex<float> sum;
	for (size_t k = 0; k < _length; ++k)
	{
		const size_t place = symbol * kSamplesPerSymbol + k; // further on by the filter's reach
		if (place >= _length / 2 && place - _length / 2 < samples.size())
			sum += samples[place - _length / 2] * std::complex<float>(_real[2 * k], _imaginary[2 * k]);
	}
	return sum;
}

// How many symbols of a signal it learns from. The last one has a few samples left after its filter.
size_t SymbolEqualizer::LearningCount(size_t samples) const
{
	return samples < _length ? 0 : (samples - _length + 1) / kLearningStep;
}

// The covariance of two samples of the filter is the sum of their products in all symbols. The same pair one learning
// step further on has the same products, except for the first and the last one. So only pairs that begin within the
// first step have to be added up.
void SymbolEqualizer::AddSamples(std::span<const std::complex<float>> samples)
{
	static_assert(kLearningStep == 2 * Float8::kComplexSize);
	const size_t count = LearningCount(samples.size());
	if (count == 0)
		return;
	std::ranges::fill(_triangle, 0.0);
	for (size_t begin = 0; begin < count; begin += kSymbolsAtOnce)
	{
		const std::complex<float>* const first = &samples[begin * kLearningStep];
		const std::complex<float>* const end = first + std::min(kSymbolsAtOnce, count - begin) * kLearningStep;
		for (size_t distance = 0; distance < _length; ++distance)
		{
			std::array<Float8, 2> straight; // products of real with real and imaginary with imaginary parts
			std::array<Float8, 2> crossed;
			for (const std::complex<float>* sample = first; sample < end; sample += kLearningStep)
			{
				for (size_t half = 0; half < 2; ++half)
				{
					const Float8 a = Float8::Load(sample + half * Float8::kComplexSize);
					const Float8 b = Float8::Load(sample + half * Float8::kComplexSize + distance);
					straight[half] = MultiplyAdd(a, b, straight[half]);
					crossed[half] = MultiplyAdd(a, SwapRealImaginary(b), crossed[half]);
				}
			}
			std::array<float, 2 * kLearningStep> real;
			std::array<float, 2 * kLearningStep> imaginary;
			for (size_t half = 0; half < 2; ++half)
			{
				straight[half].Store(&real[half * Float8::kSize]);
				crossed[half].Store(&imaginary[half * Float8::kSize]);
			}
			for (size_t row = 0; row < std::min(kLearningStep, _length - distance); ++row)
			{
				_triangle[row * _length + row + distance] += std::complex<double>(real[2 * row] + real[2 * row + 1],
					imaginary[2 * row] - imaginary[2 * row + 1]);
			}
		}
	}
	for (size_t row = 0; row < _length; ++row)
	{
		for (size_t column = row; column < _length; ++column)
		{
			std::complex<double>& sum = _triangle[row * _length + column];
			if (row >= kLearningStep)
			{
				const size_t before = row - kLearningStep;
				const size_t distance = column - row;
				const size_t after = before + count * kLearningStep;
				const auto product = [&](size_t place)
				{
					return std::complex<double>(std::conj(samples[place]) * samples[place + distance]);
				};
				sum = _triangle[before * _length + before + distance] - product(before) + product(after);
			}
			Covariance(row, column) += sum;
		}
	}
}

void SymbolEqualizer::AddSymbols(std::span<const std::complex<float>> samples,
	std::span<const std::complex<float>> symbols)
{
	assert(samples.size() == symbols.size() * kSamplesPerSymbol);
	const size_t count = LearningCount(samples.size());
	for (size_t begin = 0; begin < count; begin += kSymbolsAtOnce)
	{
		const size_t end = std::min(begin + kSymbolsAtOnce, count);
		for (size_t k = 0; k < _length; k += Float8::kComplexSize)
		{
			Float8 reals;
			Float8 imaginaries;
			for (size_t i = begin; i < end; ++i)
			{
				const size_t place = i * kLearningStep;
				const std::complex<float> symbol = symbols[(place + _length / 2) / kSamplesPerSymbol];
				const Float8 values = Float8::Load(&samples[place + k]);
				reals = MultiplyAdd(values, Float8(symbol.real()), reals);
				imaginaries = MultiplyAdd(values, Float8(symbol.imag()), imaginaries);
			}
			std::array<std::complex<float>, Float8::kComplexSize> sums;
			SubtractTimesI(reals, imaginaries).Store(sums.data());
			for (size_t n = 0; n < std::min(sums.size(), _length - k); ++n)
				_correlation[k + n] += std::conj(sums[n]);
		}
	}
}

// Solves covariance * filter = correlation, by splitting the covariance into a triangle and its mirror image (Cholesky)
void SymbolEqualizer::Learn()
{
	double power = 0;
	for (size_t i = 0; i < _length; ++i)
		power += Covariance(i, i).real();
	const double loading = kLoading * power / static_cast<double>(_length);
	const auto lower = [this](size_t row, size_t column) -> std::complex<double>&
	{
		return _triangle[row * _length + column];
	};
	for (size_t row = 0; row < _length; ++row)
	{
		for (size_t column = 0; column <= row; ++column)
		{
			std::complex<double> rest = std::conj(Covariance(column, row));
			for (size_t k = 0; k < column; ++k)
				rest -= lower(row, k) * std::conj(lower(column, k));
			lower(row, column) = row == column ? std::sqrt(rest.real() + loading) : rest / lower(column, column).real();
		}
	}
	for (size_t row = 0; row < _length; ++row)
	{
		std::complex<double> rest = _correlation[row];
		for (size_t k = 0; k < row; ++k)
			rest -= lower(row, k) * _solution[k];
		_solution[row] = rest / lower(row, row).real();
	}
	for (size_t row = _length; row-- > 0;)
	{
		std::complex<double> rest = _solution[row];
		for (size_t k = row + 1; k < _length; ++k)
			rest -= std::conj(lower(k, row)) * _solution[k];
		_solution[row] = rest / lower(row, row).real();
	}
	SetCoefficients(_solution);
	std::ranges::fill(_correlation, 0.0);
}

} // namespace dsp
