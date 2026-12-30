// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/SymbolEqualizer.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <utility>

namespace dsp
{

using base::Float8;

// Added to the covariance, as a part of the average power: noise that keeps the filter small where there is no signal
constexpr double kLoading = 1e-3;
// Adding up many numbers in single precision would get inexact
constexpr size_t kSymbolsAtOnce = 512;
// Vectors of symbols, or taps, or distances: with fewer, the CPU would wait for each addition before it can begin the
// next one, and with more, the sums wouldn't fit into its registers
constexpr size_t kVectorsAtOnce = 4;
constexpr size_t kTapsAtOnce = 6;
constexpr size_t kDistancesAtOnce = 5;

SymbolEqualizer::SymbolEqualizer(size_t reach)
	: _length(2 * reach * kSamplesPerSymbol + 1), _real(_length), _imaginary(_length),
	  _even(base::kPageSize / sizeof(std::complex<float>)), _odd(_even.Size()), _covariance(_length * _length),
	  _correlation(_length), _triangle(_length * _length), _solution(_length)
{
	constexpr size_t kMultiple = kVectorsAtOnce * Float8::kComplexSize;
	_pieceSymbols = (_even.Size() - _length / kSamplesPerSymbol) / kMultiple * kMultiple;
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
		_real[i] = static_cast<float>(coefficients[i].real());
		_imaginary[i] = static_cast<float>(coefficients[i].imag());
	}
}

// For so many symbols, of which the filter of the first one begins with the first sample. It may lie before the signal.
void SymbolEqualizer::Split(std::span<const std::complex<float>> samples, ptrdiff_t first, size_t symbols)
{
	const size_t count = symbols + _length / kSamplesPerSymbol;
	constexpr size_t kLoaded = 2 * Float8::kComplexSize;
	for (size_t i = 0; i < count; i += Float8::kComplexSize)
	{
		const ptrdiff_t place = first + static_cast<ptrdiff_t>(kSamplesPerSymbol * i);
		std::array<std::complex<float>, kLoaded> edge;
		const std::complex<float>* source = edge.data();
		if (place >= 0 && place + std::ssize(edge) <= std::ssize(samples))
			source = &samples[static_cast<size_t>(place)];
		else
		{
			for (size_t k = 0; k < kLoaded; ++k)
			{
				const ptrdiff_t at = place + static_cast<ptrdiff_t>(k);
				edge[k] = at >= 0 && at < std::ssize(samples) ? samples[static_cast<size_t>(at)] : 0;
			}
		}
		const auto [even, odd] = SplitEvenOdd(Float8::Load(source), Float8::Load(source + Float8::kComplexSize));
		even.Store(&_even[i]);
		odd.Store(&_odd[i]);
	}
}

void SymbolEqualizer::Equalize(std::span<const std::complex<float>> samples, std::span<std::complex<float>> symbols)
{
	assert(samples.size() == symbols.size() * kSamplesPerSymbol);
	const auto calculate = [this]<size_t... v>(size_t symbol, std::complex<float>* results, std::index_sequence<v...>)
	{
		std::array<Float8, kVectorsAtOnce> reals;
		std::array<Float8, kVectorsAtOnce> imaginaries;
		const auto add = [&](const std::complex<float>* source, size_t tap)
		{
			const Float8 real(_real[tap]);
			const Float8 imaginary(_imaginary[tap]);
			const auto addVector = [&](size_t vector)
			{
				const Float8 values = Float8::LoadOnce(source + vector * Float8::kComplexSize);
				reals[vector] = MultiplyAdd(values, real, reals[vector]);
				imaginaries[vector] = MultiplyAdd(values, imaginary, imaginaries[vector]);
			};
			(addVector(v), ...);
		};
		const std::complex<float>* const even = &_even[symbol];
		const std::complex<float>* const odd = &_odd[symbol];
		for (size_t k = 0; k < _length / 2; ++k)
		{
			add(even + k, 2 * k);
			add(odd + k, 2 * k + 1);
		}
		add(even + _length / 2, _length - 1);
		(AddTimesI(reals[v], imaginaries[v]).Store(results + v * Float8::kComplexSize), ...);
	};

	constexpr size_t kAtOnce = kVectorsAtOnce * Float8::kComplexSize;
	constexpr auto kVectors = std::make_index_sequence<kVectorsAtOnce>();
	for (size_t begin = 0; begin < symbols.size(); begin += _pieceSymbols)
	{
		const std::span<std::complex<float>> piece =
			symbols.subspan(begin, std::min(_pieceSymbols, symbols.size() - begin));
		const size_t rounded = (piece.size() + kAtOnce - 1) / kAtOnce * kAtOnce;
		Split(samples, static_cast<ptrdiff_t>(begin * kSamplesPerSymbol) - std::ssize(_real) / 2, rounded);
		size_t i = 0;
		for (; i + kAtOnce <= piece.size(); i += kAtOnce)
			calculate(i, &piece[i], kVectors);
		if (i < piece.size())
		{
			std::array<std::complex<float>, kAtOnce> last;
			calculate(i, last.data(), kVectors);
			std::copy_n(last.begin(), piece.size() - i, &piece[i]);
		}
	}
}

// How many symbols of a signal it learns from: those whose filter has samples everywhere, in whole vectors
size_t SymbolEqualizer::LearningCount(size_t samples) const
{
	if (samples < _length)
		return 0;
	return ((samples - _length) / kSamplesPerSymbol + 1) / Float8::kComplexSize * Float8::kComplexSize;
}

// The covariance of two samples of the filter is the sum of their products in all symbols. The same pair one
// symbol further on has the same products, except for the first and the last one. So only pairs that begin within the
// first symbol have to be added up.
void SymbolEqualizer::AddSamples(std::span<const std::complex<float>> samples)
{
	const size_t count = LearningCount(samples.size());
	if (count == 0)
		return;
	std::ranges::fill(_triangle, 0.0);
	const auto add = [&]<size_t... d>(std::span<const std::complex<float>> piece, size_t firstDistance,
		std::index_sequence<d...>)
	{
		std::array<Float8, sizeof...(d)> straight; // products of real with real and imaginary with imaginary parts
		std::array<Float8, sizeof...(d)> crossed;
		for (size_t i = 0; i < piece.size(); i += Float8::kComplexSize)
		{
			const std::complex<float>* const source = piece.data() + i;
			const Float8 values = Float8::Load(source);
			const Float8 swapped = SwapRealImaginary(values);
			const auto addDistance = [&](size_t distance)
			{
				const Float8 others = Float8::LoadOnce(source + firstDistance + distance);
				straight[distance] = MultiplyAdd(others, values, straight[distance]);
				crossed[distance] = MultiplyAdd(others, swapped, crossed[distance]);
			};
			(addDistance(d), ...);
		}
		const auto keep = [&](size_t distance)
		{
			std::array<float, Float8::kSize> real;
			std::array<float, Float8::kSize> imaginary;
			straight[distance].Store(real.data());
			crossed[distance].Store(imaginary.data());
			for (size_t lane = 0; lane < Float8::kComplexSize; ++lane)
			{
				const size_t row = lane % kSamplesPerSymbol;
				const size_t column = row + firstDistance + distance;
				if (column < _length)
				{
					_triangle[row * _length + column] += std::complex<double>(real[2 * lane] + real[2 * lane + 1],
						imaginary[2 * lane + 1] - imaginary[2 * lane]);
				}
			}
		};
		(keep(d), ...);
	};
	for (size_t begin = 0; begin < count; begin += kSymbolsAtOnce)
	{
		const std::span<const std::complex<float>> piece = samples.subspan(begin * kSamplesPerSymbol,
			std::min(kSymbolsAtOnce, count - begin) * kSamplesPerSymbol);
		size_t distance = 0;
		for (; distance + kDistancesAtOnce <= _length; distance += kDistancesAtOnce)
			add(piece, distance, std::make_index_sequence<kDistancesAtOnce>());
		for (; distance < _length; ++distance)
			add(piece, distance, std::index_sequence<0>());
	}
	for (size_t row = 0; row < _length; ++row)
	{
		for (size_t column = row; column < _length; ++column)
		{
			std::complex<double>& sum = _triangle[row * _length + column];
			if (row >= kSamplesPerSymbol)
			{
				const size_t before = row - kSamplesPerSymbol;
				const size_t distance = column - row;
				const size_t after = before + count * kSamplesPerSymbol;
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
	for (size_t begin = 0; begin < count; begin += _pieceSymbols)
	{
		const size_t pieceSymbols = std::min(_pieceSymbols, count - begin);
		// The filter of the first symbol that it learns from begins with the first sample
		const std::complex<float>* const wanted = &symbols[begin + _length / 2 / kSamplesPerSymbol];
		Split(samples, static_cast<ptrdiff_t>(begin * kSamplesPerSymbol), pieceSymbols);
		const auto add = [&]<size_t... t>(size_t firstTap, std::index_sequence<t...>)
		{
			const std::complex<float>* const source = SamplesOfTap(firstTap);
			std::array<Float8, sizeof...(t)> straight;
			std::array<Float8, sizeof...(t)> crossed;
			for (size_t i = 0; i < pieceSymbols; i += Float8::kComplexSize)
			{
				const Float8 values = Float8::Load(wanted + i);
				const Float8 swapped = SwapRealImaginary(values);
				((straight[t] = MultiplyAdd(Float8::Load(source + i + t), values, straight[t])), ...);
				((crossed[t] = MultiplyAdd(Float8::Load(source + i + t), swapped, crossed[t])), ...);
			}
			const auto keep = [&](size_t tap)
			{
				const std::complex<float> parts = crossed[tap].ComplexSum();
				_correlation[firstTap + 2 * tap] += std::complex<double>(straight[tap].Sum(), parts.real() - parts.imag());
			};
			(keep(t), ...);
		};
		for (const size_t parity : {0, 1})
		{
			size_t tap = parity;
			for (; tap + 2 * (kTapsAtOnce - 1) < _length; tap += 2 * kTapsAtOnce)
				add(tap, std::make_index_sequence<kTapsAtOnce>());
			for (; tap < _length; tap += 2)
				add(tap, std::index_sequence<0>());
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
