// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// All variants take their coefficients from the same table as dsp::Resampler: 129 filters, interpolated between two
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <span>
#include <vector>

namespace variants
{

using base::Float8;
using Complex = std::complex<float>;

constexpr size_t kFilterCount = 128;

struct ResamplerDesign
{
	size_t length = 0;
	std::vector<float> filters; // kFilterCount + 1, one after the other

	ResamplerDesign(double inputRate, double outputRate, double passband, size_t multiple)
	{
		constexpr double kStopbandDb = 86;
		const double stopband = std::min(inputRate, outputRate) - passband;
		const double cutoff = (passband + stopband) / 2 / inputRate;
		const size_t shortest =
			static_cast<size_t>(dsp::KaiserLength(kStopbandDb, (stopband - passband) / inputRate));
		// The same window as the baseline, whose length is a multiple of 4, with zeros at the end if need be
		const size_t windowLength = (shortest + 3) / 4 * 4;
		length = (windowLength + multiple - 1) / multiple * multiple;
		filters.resize((kFilterCount + 1) * length);
		const double reach = static_cast<double>(windowLength) / 2;
		for (size_t i = 0; i <= kFilterCount; ++i)
		{
			std::vector<double> filter(windowLength);
			double sum = 0;
			for (size_t k = 0; k < windowLength; ++k)
			{
				const double distance = static_cast<double>(k) - (reach - 1) - static_cast<double>(i) / kFilterCount;
				const double angle = 2 * std::numbers::pi * cutoff * distance;
				filter[k] = (angle == 0 ? 1 : std::sin(angle) / angle)
					* dsp::KaiserWindow(distance / reach, kStopbandDb);
				sum += filter[k];
			}
			for (size_t k = 0; k < windowLength; ++k)
				filters[i * length + k] = static_cast<float>(filter[k] / sum);
		}
	}
};

// What the variants share: the samples left over, and the position as a 64-bit integer in units of 2^-32 samples or as
// a double
template <class Kernel>
class ResamplerFrame
{
public:
	ResamplerFrame(double inputRate, double outputRate, double passband, size_t maxInput)
		: _step(inputRate / outputRate), _kernel(ResamplerDesign(inputRate, outputRate, passband, Kernel::kMultiple)),
		  _samples(_kernel.Length() + maxInput + 16)
	{
		_count = _kernel.Length() - 1;
		// The baseline's filter may be shorter: its first result comes from the same samples
	}

	int Process(std::span<const Complex> input, Complex* output)
	{
		std::ranges::copy(input, &_samples[_count]);
		_count += input.size();
		int written = 0;
		const double end = static_cast<double>(_count + 1) - static_cast<double>(_kernel.Length());
		for (; _position < end; _position += _step)
		{
			const auto first = static_cast<size_t>(static_cast<int64_t>(_position));
			const double filterPosition = (_position - static_cast<double>(static_cast<int64_t>(first))) * kFilterCount;
			const auto index = static_cast<size_t>(static_cast<int64_t>(filterPosition));
			const float weight = static_cast<float>(filterPosition - static_cast<double>(static_cast<int64_t>(index)));
			output[written++] = _kernel.Calculate(&_samples[first], index, weight);
		}
		const size_t used = std::min(static_cast<size_t>(_position), _count);
		std::copy(&_samples[used], &_samples[_count], _samples.Data());
		_count -= used;
		_position -= static_cast<double>(used);
		return written;
	}

private:
	double _step;
	Kernel _kernel;
	base::AlignedBuffer<Complex> _samples;
	size_t _count = 0;
	double _position = 0;
};

// Two sums for each of the two filters, so that twice as many products are on their way
class TwoSumsKernel
{
public:
	static constexpr size_t kMultiple = 8;
	explicit TwoSumsKernel(ResamplerDesign design) : _length(design.length), _filters(design.filters.size())
	{
		std::ranges::copy(design.filters, _filters.Data());
	}
	size_t Length() const { return _length; }

	Complex Calculate(const Complex* samples, size_t index, float weight) const
	{
		const float* const before = &_filters[index * _length];
		const float* const after = before + _length;
		Float8 before0, before1, after0, after1;
		for (size_t k = 0; k < _length; k += 8)
		{
			const Float8 s0 = Float8::Load(samples + k);
			const Float8 s1 = Float8::Load(samples + k + 4);
			before0 = MultiplyAdd(s0, Float8::LoadTwice(before + k), before0);
			before1 = MultiplyAdd(s1, Float8::LoadTwice(before + k + 4), before1);
			after0 = MultiplyAdd(s0, Float8::LoadTwice(after + k), after0);
			after1 = MultiplyAdd(s1, Float8::LoadTwice(after + k + 4), after1);
		}
		const Float8 sumBefore = before0 + before1;
		return MultiplyAdd((after0 + after1) - sumBefore, Float8(weight), sumBefore).ComplexSum();
	}

private:
	size_t _length;
	base::AlignedBuffer<float> _filters;
};

// Interpolates the coefficients first, from a table of filters and of their differences, and then multiplies only
// once. kSums: how many sums are side by side, each for 4 coefficients.
template <size_t kSums>
class InterpolateFirstKernel
{
public:
	static constexpr size_t kMultiple = 8;
	explicit InterpolateFirstKernel(ResamplerDesign design)
		: _length(design.length), _table(2 * kFilterCount * design.length)
	{
		// For each 8 coefficients their values, in an order that the unpack instructions turn into pairs, and then their
		// differences to the next filter
		constexpr size_t kOrder[8] = {0, 1, 4, 5, 2, 3, 6, 7};
		for (size_t i = 0; i < kFilterCount; ++i)
			for (size_t k = 0; k < _length; k += 8)
				for (size_t e = 0; e < 8; ++e)
				{
					const float value = design.filters[i * _length + k + kOrder[e]];
					const float next = design.filters[(i + 1) * _length + k + kOrder[e]];
					_table[2 * (i * _length + k) + e] = value;
					_table[2 * (i * _length + k) + 8 + e] = next - value;
				}
	}
	size_t Length() const { return _length; }

	Complex Calculate(const Complex* samples, size_t index, float weight) const
	{
		const float* table = &_table[2 * index * _length];
		const Float8 weights(weight);
		__m256 sum0 = _mm256_setzero_ps();
		__m256 sum1 = sum0;
		__m256 sum2 = sum0;
		__m256 sum3 = sum0;
		size_t k = 0;
		const auto step = [&](size_t offset, __m256& a, __m256& b)
		{
			const __m256 values = MultiplyAdd(
				weights, Float8::Load(table + 2 * offset + 8), Float8::Load(table + 2 * offset)).Value();
			a = _mm256_fmadd_ps(Float8::Load(samples + offset).Value(), _mm256_unpacklo_ps(values, values), a);
			b = _mm256_fmadd_ps(Float8::Load(samples + offset + 4).Value(), _mm256_unpackhi_ps(values, values), b);
		};
		if constexpr (kSums == 4)
			for (; k + 16 <= _length; k += 16)
			{
				step(k, sum0, sum1);
				step(k + 8, sum2, sum3);
			}
		for (; k < _length; k += 8)
			step(k, sum0, sum1);
		return Float8(_mm256_add_ps(_mm256_add_ps(sum0, sum1), _mm256_add_ps(sum2, sum3))).ComplexSum();
	}

private:
	size_t _length;
	base::AlignedBuffer<float> _table;
};

// Real and imaginary parts apart: 8 coefficients work on 8 real parts and 8 imaginary parts, without any shuffling
class SplitResampler
{
public:
	SplitResampler(double inputRate, double outputRate, double passband, size_t maxInput)
		: _step(inputRate / outputRate)
	{
		const ResamplerDesign design(inputRate, outputRate, passband, 8);
		_length = design.length;
		_table.Reset(2 * kFilterCount * _length);
		for (size_t i = 0; i < kFilterCount; ++i)
			for (size_t k = 0; k < _length; k += 8)
				for (size_t e = 0; e < 8; ++e)
				{
					const float value = design.filters[i * _length + k + e];
					_table[2 * (i * _length + k) + e] = value;
					_table[2 * (i * _length + k) + 8 + e] = design.filters[(i + 1) * _length + k + e] - value;
				}
		_real.Reset(_length + maxInput + 16);
		_imaginary.Reset(_length + maxInput + 16);
		_count = _length - 1;
	}

	int Process(std::span<const Complex> input, Complex* output)
	{
		size_t i = 0;
		for (; i + 8 <= input.size(); i += 8)
		{
			const auto [real, imaginary] = SplitRealImaginary(Float8::Load(&input[i]), Float8::Load(&input[i + 4]));
			real.Store(&_real[_count + i]);
			imaginary.Store(&_imaginary[_count + i]);
		}
		for (; i < input.size(); ++i)
		{
			_real[_count + i] = input[i].real();
			_imaginary[_count + i] = input[i].imag();
		}
		_count += input.size();
		int written = 0;
		const double end = static_cast<double>(_count + 1) - static_cast<double>(_length);
		for (; _position < end; _position += _step)
		{
			const auto first = static_cast<int64_t>(_position);
			const double filterPosition = (_position - static_cast<double>(first)) * kFilterCount;
			const auto index = static_cast<int64_t>(filterPosition);
			output[written++] = Calculate(static_cast<size_t>(first), static_cast<size_t>(index),
				static_cast<float>(filterPosition - static_cast<double>(index)));
		}
		const size_t used = std::min(static_cast<size_t>(_position), _count);
		std::copy(&_real[used], &_real[_count], _real.Data());
		std::copy(&_imaginary[used], &_imaginary[_count], _imaginary.Data());
		_count -= used;
		_position -= static_cast<double>(used);
		return written;
	}

private:
	Complex Calculate(size_t first, size_t index, float weight) const
	{
		const float* const table = &_table[2 * index * _length];
		const float* const real = &_real[first];
		const float* const imaginary = &_imaginary[first];
		const Float8 weights(weight);
		Float8 real0, real1, imaginary0, imaginary1;
		size_t k = 0;
		for (; k + 16 <= _length; k += 16)
		{
			const Float8 c0 = MultiplyAdd(weights, Float8::Load(table + 2 * k + 8), Float8::Load(table + 2 * k));
			const Float8 c1 = MultiplyAdd(weights, Float8::Load(table + 2 * k + 24), Float8::Load(table + 2 * k + 16));
			real0 = MultiplyAdd(c0, Float8::Load(real + k), real0);
			imaginary0 = MultiplyAdd(c0, Float8::Load(imaginary + k), imaginary0);
			real1 = MultiplyAdd(c1, Float8::Load(real + k + 8), real1);
			imaginary1 = MultiplyAdd(c1, Float8::Load(imaginary + k + 8), imaginary1);
		}
		for (; k < _length; k += 8)
		{
			const Float8 c = MultiplyAdd(weights, Float8::Load(table + 2 * k + 8), Float8::Load(table + 2 * k));
			real0 = MultiplyAdd(c, Float8::Load(real + k), real0);
			imaginary0 = MultiplyAdd(c, Float8::Load(imaginary + k), imaginary0);
		}
		// Both sums at once
		const __m256 pairs = _mm256_hadd_ps((real0 + real1).Value(), (imaginary0 + imaginary1).Value());
		const __m128 four = _mm_add_ps(_mm256_castps256_ps128(pairs), _mm256_extractf128_ps(pairs, 1));
		const __m128 two = _mm_hadd_ps(four, four);
		Complex result;
		_mm_storel_pi(reinterpret_cast<__m64*>(&result), two);
		return result;
	}

	double _step;
	size_t _length = 0;
	base::AlignedBuffer<float> _table;
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	size_t _count = 0;
	double _position = 0;
};

// Like SplitResampler, but with the plain filters as the only table, which half as much memory is enough for, and
// optionally with the position as an integer in units of 2^-44 samples, and with the next filters fetched in advance
template <bool kIsInteger, bool kFetchesAhead, bool kIsWide = true>
class SmallTableResampler
{
public:
	SmallTableResampler(double inputRate, double outputRate, double passband, size_t maxInput)
		: _step(inputRate / outputRate), _integerStep(static_cast<uint64_t>(std::llround(_step * kOne)))
	{
		const ResamplerDesign design(inputRate, outputRate, passband, 8);
		_length = design.length;
		_table.Reset(design.filters.size());
		std::ranges::copy(design.filters, _table.Data());
		_real.Reset(_length + maxInput + 16);
		_imaginary.Reset(_length + maxInput + 16);
		_count = _length - 1;
	}

	int Process(std::span<const Complex> input, Complex* output)
	{
		size_t i = 0;
		for (; i + 8 <= input.size(); i += 8)
		{
			const auto [real, imaginary] = SplitRealImaginary(Float8::Load(&input[i]), Float8::Load(&input[i + 4]));
			real.Store(&_real[_count + i]);
			imaginary.Store(&_imaginary[_count + i]);
		}
		for (; i < input.size(); ++i)
		{
			_real[_count + i] = input[i].real();
			_imaginary[_count + i] = input[i].imag();
		}
		_count += input.size();
		int written = 0;
		size_t used = 0;
		if constexpr (kIsInteger)
		{
			const uint64_t end = static_cast<uint64_t>(_count + 1 - std::min(_count + 1, _length)) << kFractionBits;
			uint64_t position = _integerPosition;
			for (; position < end; position += _integerStep)
			{
				constexpr int kWeightBits = kFractionBits - 7; // below the 128 filters
				constexpr uint64_t kWeightMask = (uint64_t{1} << 23) - 1;
				if constexpr (kFetchesAhead)
				{
					const uint64_t later = position + 2 * _integerStep;
					const char* const next =
						reinterpret_cast<const char*>(&_table[(later >> kWeightBits & 127) * _length]);
					for (size_t line = 0; line < 2 * _length * sizeof(float); line += 64)
						_mm_prefetch(next + line, _MM_HINT_T0);
				}
				const auto weight = static_cast<int32_t>(position >> (kWeightBits - 23) & kWeightMask);
				Calculate(position >> kFractionBits, position >> kWeightBits & 127,
					static_cast<float>(weight) * 0x1p-23f, output + written++);
			}
			used = std::min(static_cast<size_t>(position >> kFractionBits), _count);
			_integerPosition = position - (static_cast<uint64_t>(used) << kFractionBits);
		}
		else
		{
			const double end = static_cast<double>(_count + 1) - static_cast<double>(_length);
			for (; _position < end; _position += _step)
			{
				const auto first = static_cast<int64_t>(_position);
				const double filterPosition = (_position - static_cast<double>(first)) * kFilterCount;
				const auto index = static_cast<int64_t>(filterPosition);
				Calculate(static_cast<size_t>(first), static_cast<size_t>(index),
					static_cast<float>(filterPosition - static_cast<double>(index)), output + written++);
			}
			used = std::min(static_cast<size_t>(_position), _count);
			_position -= static_cast<double>(used);
		}
		std::copy(&_real[used], &_real[_count], _real.Data());
		std::copy(&_imaginary[used], &_imaginary[_count], _imaginary.Data());
		_count -= used;
		return written;
	}

private:
	static constexpr int kFractionBits = 44;
	static constexpr double kOne = 0x1p44;

	void Calculate(size_t first, size_t index, float weight, Complex* output) const
	{
		const float* const before = &_table[index * _length];
		const float* const after = before + _length;
		const float* const real = &_real[first];
		const float* const imaginary = &_imaginary[first];
		const Float8 weights(weight);
		const auto interpolate = [&](size_t k)
		{
			const Float8 value = Float8::Load(before + k);
			return MultiplyAdd(weights, Float8::Load(after + k) - value, value);
		};
		Float8 real0, real1, imaginary0, imaginary1;
		size_t k = 0;
		if constexpr (kIsWide)
			for (; k + 16 <= _length; k += 16)
			{
				const Float8 c0 = interpolate(k);
				const Float8 c1 = interpolate(k + 8);
				real0 = MultiplyAdd(c0, Float8::Load(real + k), real0);
				imaginary0 = MultiplyAdd(c0, Float8::Load(imaginary + k), imaginary0);
				real1 = MultiplyAdd(c1, Float8::Load(real + k + 8), real1);
				imaginary1 = MultiplyAdd(c1, Float8::Load(imaginary + k + 8), imaginary1);
			}
		for (; k < _length; k += 8)
		{
			const Float8 c = interpolate(k);
			real0 = MultiplyAdd(c, Float8::Load(real + k), real0);
			imaginary0 = MultiplyAdd(c, Float8::Load(imaginary + k), imaginary0);
		}
		if constexpr (kIsWide)
		{
			real0 += real1;
			imaginary0 += imaginary1;
		}
		const __m256 pairs = _mm256_hadd_ps(real0.Value(), imaginary0.Value());
		const __m128 four = _mm_add_ps(_mm256_castps256_ps128(pairs), _mm256_extractf128_ps(pairs, 1));
		_mm_storel_pi(reinterpret_cast<__m64*>(output), _mm_hadd_ps(four, four));
	}

	double _step;
	uint64_t _integerStep;
	size_t _length = 0;
	base::AlignedBuffer<float> _table;
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	size_t _count = 0;
	double _position = 0;
	uint64_t _integerPosition = 0;
};

// Integer positions, and the sums of four results are added up together at the end.
// kHasDifferences: the table also has the differences between the filters
template <bool kHasDifferences>
class BatchResampler
{
public:
	BatchResampler(double inputRate, double outputRate, double passband, size_t maxInput)
		: _step(static_cast<uint64_t>(std::llround(inputRate / outputRate * 0x1p44)))
	{
		const ResamplerDesign design(inputRate, outputRate, passband, 8);
		_length = design.length;
		if constexpr (kHasDifferences)
		{
			_table.Reset(2 * kFilterCount * _length);
			for (size_t i = 0; i < kFilterCount; ++i)
				for (size_t k = 0; k < _length; ++k)
				{
					const float value = design.filters[i * _length + k];
					const size_t place = 2 * (i * _length + k / 8 * 8) + k % 8;
					_table[place] = value;
					_table[place + 8] = design.filters[(i + 1) * _length + k] - value;
				}
		}
		else
		{
			_table.Reset(design.filters.size());
			std::ranges::copy(design.filters, _table.Data());
		}
		_real.Reset(_length + maxInput + 16);
		_imaginary.Reset(_length + maxInput + 16);
		_count = _length - 1;
	}

	int Process(std::span<const Complex> input, Complex* output)
	{
		size_t i = 0;
		for (; i + 8 <= input.size(); i += 8)
		{
			const auto [real, imaginary] = SplitRealImaginary(Float8::Load(&input[i]), Float8::Load(&input[i + 4]));
			real.Store(&_real[_count + i]);
			imaginary.Store(&_imaginary[_count + i]);
		}
		for (; i < input.size(); ++i)
		{
			_real[_count + i] = input[i].real();
			_imaginary[_count + i] = input[i].imag();
		}
		_count += input.size();
		const uint64_t end = static_cast<uint64_t>(_count + 1 - std::min(_count + 1, _length)) << 44;
		uint64_t position = _position;
		Complex* const start = output;
		for (; position + 3 * _step < end; position += 4 * _step, output += 4)
		{
			__m256 a = Pair(position);
			__m256 b = Pair(position + _step);
			__m256 c = Pair(position + 2 * _step);
			__m256 d = Pair(position + 3 * _step);
			a = _mm256_hadd_ps(a, b); // each half: re im re im of the first and the second result
			c = _mm256_hadd_ps(c, d);
			const __m256 sums =
				_mm256_add_ps(_mm256_permute2f128_ps(a, c, 0x20), _mm256_permute2f128_ps(a, c, 0x31));
			_mm256_storeu_ps(reinterpret_cast<float*>(output), sums);
		}
		for (; position < end; position += _step, ++output)
		{
			const __m256 a = Pair(position);
			const __m128 four = _mm_add_ps(_mm256_castps256_ps128(a), _mm256_extractf128_ps(a, 1));
			_mm_storel_pi(reinterpret_cast<__m64*>(output), _mm_hadd_ps(four, four));
		}
		const size_t used = std::min(static_cast<size_t>(position >> 44), _count);
		_position = position - (static_cast<uint64_t>(used) << 44);
		std::copy(&_real[used], &_real[_count], _real.Data());
		std::copy(&_imaginary[used], &_imaginary[_count], _imaginary.Data());
		_count -= used;
		return static_cast<int>(output - start);
	}

private:
	// The result still in eight parts: of each half, the first two belong to the real part
	__m256 Pair(uint64_t position) const
	{
		const size_t first = position >> 44;
		const size_t index = position >> 37 & 127;
		const Float8 weights(static_cast<float>(static_cast<int32_t>(position >> 14 & 0x7fffff)) * 0x1p-23f);
		const float* const table = &_table[(kHasDifferences ? 2 : 1) * index * _length];
		const float* const real = &_real[first];
		const float* const imaginary = &_imaginary[first];
		const auto coefficients = [&](size_t k)
		{
			if constexpr (kHasDifferences)
				return MultiplyAdd(weights, Float8::Load(table + 2 * k + 8), Float8::Load(table + 2 * k));
			const Float8 value = Float8::Load(table + k);
			return MultiplyAdd(weights, Float8::Load(table + _length + k) - value, value);
		};
		Float8 real0, real1, imaginary0, imaginary1;
		size_t k = 0;
		for (; k + 16 <= _length; k += 16)
		{
			const Float8 c0 = coefficients(k);
			const Float8 c1 = coefficients(k + 8);
			real0 = MultiplyAdd(c0, Float8::Load(real + k), real0);
			imaginary0 = MultiplyAdd(c0, Float8::Load(imaginary + k), imaginary0);
			real1 = MultiplyAdd(c1, Float8::Load(real + k + 8), real1);
			imaginary1 = MultiplyAdd(c1, Float8::Load(imaginary + k + 8), imaginary1);
		}
		for (; k < _length; k += 8)
		{
			const Float8 c = coefficients(k);
			real0 = MultiplyAdd(c, Float8::Load(real + k), real0);
			imaginary0 = MultiplyAdd(c, Float8::Load(imaginary + k), imaginary0);
		}
		return _mm256_hadd_ps((real0 + real1).Value(), (imaginary0 + imaginary1).Value());
	}

	uint64_t _step;
	size_t _length = 0;
	base::AlignedBuffer<float> _table;
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	size_t _count = 0;
	uint64_t _position = 0;
};

} // namespace variants
