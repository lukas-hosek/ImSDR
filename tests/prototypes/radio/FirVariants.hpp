// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "FftVariants.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace variants
{

// Direct: results side by side in kVectors vectors, so that no addition waits for the one before
template <size_t kVectors, bool kIsReal>
class DirectFir
{
public:
	DirectFir(std::span<const std::complex<double>> response, size_t maxInput)
		: _length(response.size()), _real(_length), _imaginary(_length), _samples(_length - 1 + maxInput + 32)
	{
		for (size_t i = 0; i < _length; ++i)
		{
			_real[i] = static_cast<float>(response[_length - 1 - i].real());
			_imaginary[i] = static_cast<float>(response[_length - 1 - i].imag());
		}
	}

	void Process(std::span<Complex> samples)
	{
		std::ranges::copy(samples, &_samples[_length - 1]);
		size_t i = 0;
		for (; i + 4 * kVectors <= samples.size(); i += 4 * kVectors)
			Calculate<kVectors>(i, &samples[i]);
		for (; i + 4 <= samples.size(); i += 4)
			Calculate<1>(i, &samples[i]);
		if (i < samples.size())
		{
			std::array<Complex, 4> last;
			Calculate<1>(i, last.data());
			std::copy_n(last.begin(), samples.size() - i, &samples[i]);
		}
		std::copy_n(&_samples[samples.size()], _length - 1, _samples.Data());
	}

private:
	template <size_t kCount>
	void Calculate(size_t position, Complex* output) const
	{
		std::array<Float8, kCount> real;
		std::array<Float8, kCount> imaginary;
		const Complex* const samples = &_samples[position];
		for (size_t i = 0; i < _length; ++i)
		{
			const Float8 re(_real[i]);
			if constexpr (kIsReal)
			{
				[&]<size_t... v>(std::index_sequence<v...>)
				{
					((real[v] = MultiplyAdd(Float8::Load(samples + i + 4 * v), re, real[v])), ...);
				}(std::make_index_sequence<kCount>());
			}
			else
			{
				const Float8 im(_imaginary[i]);
				[&]<size_t... v>(std::index_sequence<v...>)
				{
					((real[v] = MultiplyAdd(Float8::Load(samples + i + 4 * v), re, real[v])), ...);
					((imaginary[v] = MultiplyAdd(Float8::Load(samples + i + 4 * v), im, imaginary[v])), ...);
				}(std::make_index_sequence<kCount>());
			}
		}
		for (size_t v = 0; v < kCount; ++v)
			(kIsReal ? real[v] : AddTimesI(real[v], imaginary[v])).Store(output + 4 * v);
	}

	size_t _length;
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	base::AlignedBuffer<Complex> _samples;
};

// Direct, for real coefficients that are the same from both ends: adds up the two samples of each first
template <size_t kVectors>
class FoldedFir
{
public:
	FoldedFir(std::span<const std::complex<double>> response, size_t maxInput)
		: _length(response.size()), _half(_length / 2), _samples(_length - 1 + maxInput + 32)
	{
		for (size_t i = 0; i <= _half; ++i)
			_coefficients.push_back(static_cast<float>(response[i].real()));
	}

	void Process(std::span<Complex> samples)
	{
		std::ranges::copy(samples, &_samples[_length - 1]);
		size_t i = 0;
		for (; i + 4 * kVectors <= samples.size(); i += 4 * kVectors)
			Calculate<kVectors>(i, &samples[i]);
		for (; i + 4 <= samples.size(); i += 4)
			Calculate<1>(i, &samples[i]);
		if (i < samples.size())
		{
			std::array<Complex, 4> last;
			Calculate<1>(i, last.data());
			std::copy_n(last.begin(), samples.size() - i, &samples[i]);
		}
		std::copy_n(&_samples[samples.size()], _length - 1, _samples.Data());
	}

private:
	template <size_t kCount>
	void Calculate(size_t position, Complex* output) const
	{
		const Complex* const first = &_samples[position];
		const Complex* const last = first + _length - 1;
		[&]<size_t... v>(std::index_sequence<v...>)
		{
			std::array<Float8, kCount> sums{(Float8::Load(first + _half + 4 * v) * Float8(_coefficients[_half]))...};
			for (size_t i = 0; i < _half; ++i)
			{
				const Float8 coefficient(_coefficients[i]);
				((sums[v] = MultiplyAdd(Float8::Load(first + i + 4 * v) + Float8::Load(last - i + 4 * v), coefficient,
					  sums[v])),
					...);
			}
			(sums[v].Store(output + 4 * v), ...);
		}(std::make_index_sequence<kCount>());
	}

	size_t _length;
	size_t _half;
	std::vector<float> _coefficients;
	base::AlignedBuffer<Complex> _samples;
};

// Folded, with every vector in a variable of its own, so that the compiler keeps them in registers
class WrittenOutFir
{
public:
	WrittenOutFir(std::span<const std::complex<double>> response, size_t maxInput)
		: _length(response.size()), _half(_length / 2), _samples(_length - 1 + maxInput + 32)
	{
		for (size_t i = 0; i <= _half; ++i)
			_coefficients.push_back(static_cast<float>(response[_half - i].real()));
	}

	void Process(std::span<Complex> samples)
	{
		std::ranges::copy(samples, &_samples[_length - 1]);
		size_t i = 0;
		for (; i + 16 <= samples.size(); i += 16)
			Calculate(&_samples[i + _half], &samples[i]);
		if (i < samples.size())
		{
			std::array<Complex, 16> last;
			Calculate(&_samples[i + _half], last.data());
			std::copy_n(last.begin(), samples.size() - i, &samples[i]);
		}
		std::copy_n(&_samples[samples.size()], _length - 1, _samples.Data());
	}

private:
	void Calculate(const Complex* middle, Complex* output) const
	{
		const Float8 first(_coefficients[0]);
		Float8 a = Float8::Load(middle) * first;
		Float8 b = Float8::Load(middle + 4) * first;
		Float8 c = Float8::Load(middle + 8) * first;
		Float8 d = Float8::Load(middle + 12) * first;
		for (size_t i = 1; i <= _half; ++i)
		{
			const Float8 coefficient(_coefficients[i]);
			const Complex* const after = middle + i;
			const Complex* const before = middle - i;
			a = MultiplyAdd(Float8::Load(after) + Float8::Load(before), coefficient, a);
			b = MultiplyAdd(Float8::Load(after + 4) + Float8::Load(before + 4), coefficient, b);
			c = MultiplyAdd(Float8::Load(after + 8) + Float8::Load(before + 8), coefficient, c);
			d = MultiplyAdd(Float8::Load(after + 12) + Float8::Load(before + 12), coefficient, d);
		}
		a.Store(output);
		b.Store(output + 4);
		c.Store(output + 8);
		d.Store(output + 12);
	}

	size_t _length;
	size_t _half;
	std::vector<float> _coefficients; // from the middle one outwards
	base::AlignedBuffer<Complex> _samples;
};

// Not folded, in short pieces, with four copies of the samples that start one sample apart: then all loads are aligned
template <size_t kPiece>
class AlignedFir
{
public:
	AlignedFir(std::span<const std::complex<double>> response, size_t)
		: _length((response.size() + 3) / 4 * 4), _coefficients(_length), _stride((_length + kPiece + 8 + 7) / 8 * 8),
		  _copies(4 * _stride)
	{
		// The oldest sample first
		for (size_t i = 0; i < response.size(); ++i)
			_coefficients[_length - 1 - i] = static_cast<float>(response[i].real());
	}

	void Process(std::span<Complex> samples)
	{
		while (!samples.empty())
		{
			const size_t count = std::min(samples.size(), kPiece);
			Complex* const newest = &_copies[_length];
			std::copy_n(samples.data(), count, newest);
			for (size_t shift = 1; shift < 4; ++shift)
				for (size_t i = 0; i < _length + count; i += 4)
					Float8::Load(&_copies[i + shift]).Store(&_copies[shift * _stride + i]);
			for (size_t i = 0; i < count; i += 16)
			{
				if (i + 16 <= count)
				{
					Calculate(i, &samples[i]);
					continue;
				}
				std::array<Complex, 16> last;
				Calculate(i, last.data());
				std::copy_n(last.begin(), count - i, &samples[i]);
			}
			std::copy(&_copies[count], &_copies[count + _length], _copies.Data());
			samples = samples.subspan(count);
		}
	}

private:
	// The sample before the first result is at _length - 1, so the result at position needs those from position + 1 on
	void Calculate(size_t position, Complex* output) const
	{
		Float8 a, b, c, d;
		const Complex* one = &_copies[_stride + position];
		const Complex* two = &_copies[2 * _stride + position];
		const Complex* three = &_copies[3 * _stride + position];
		const Complex* four = &_copies[position + 4];
		const float* coefficient = _coefficients.Data();
		const float* const end = coefficient + _length;
		for (; coefficient != end; coefficient += 4, one += 4, two += 4, three += 4, four += 4)
		{
			const auto add = [&](const Complex* samples, float value)
			{
				const Float8 factor(value);
				a = MultiplyAdd(Float8::Load(samples), factor, a);
				b = MultiplyAdd(Float8::Load(samples + 4), factor, b);
				c = MultiplyAdd(Float8::Load(samples + 8), factor, c);
				d = MultiplyAdd(Float8::Load(samples + 12), factor, d);
			};
			add(one, coefficient[0]);
			add(two, coefficient[1]);
			add(three, coefficient[2]);
			add(four, coefficient[3]);
		}
		a.Store(output);
		b.Store(output + 4);
		c.Store(output + 8);
		d.Store(output + 12);
	}

	size_t _length;
	base::AlignedBuffer<float> _coefficients;
	size_t _stride;
	base::AlignedBuffer<Complex> _copies;
};

// The same with eight vectors of results
template <size_t kPiece, size_t kVectors>
class AlignedWideFir
{
public:
	AlignedWideFir(std::span<const std::complex<double>> response, size_t)
		: _length((response.size() + 3) / 4 * 4), _coefficients(_length),
		  _stride((_length + kPiece + 8 + 7) / 8 * 8), _copies(4 * _stride)
	{
		for (size_t i = 0; i < response.size(); ++i)
			_coefficients[_length - 1 - i] = static_cast<float>(response[i].real());
	}

	void Process(std::span<Complex> samples)
	{
		while (!samples.empty())
		{
			const size_t count = std::min(samples.size(), kPiece);
			std::copy_n(samples.data(), count, &_copies[_length]);
			for (size_t shift = 1; shift < 4; ++shift)
				for (size_t i = 0; i < _length + count; i += 4)
					Float8::Load(&_copies[i + shift]).Store(&_copies[shift * _stride + i]);
			for (size_t i = 0; i < count; i += 4 * kVectors)
			{
				if (i + 4 * kVectors <= count)
				{
					Calculate(i, reinterpret_cast<float*>(&samples[i]), std::make_index_sequence<kVectors>());
					continue;
				}
				std::array<Complex, 4 * kVectors> last;
				Calculate(i, reinterpret_cast<float*>(last.data()), std::make_index_sequence<kVectors>());
				std::copy_n(last.begin(), count - i, &samples[i]);
			}
			std::copy(&_copies[count], &_copies[count + _length], _copies.Data());
			samples = samples.subspan(count);
		}
	}

private:
	template <size_t... v>
	void Calculate(size_t position, float* output, std::index_sequence<v...>) const
	{
		__m256 sums[] = {(static_cast<void>(v), _mm256_setzero_ps())...};
		const float* const samples = reinterpret_cast<const float*>(&_copies[position]);
		const size_t stride = 2 * _stride;
		for (size_t i = 0; i < _length; i += 4)
		{
			const float* const base = samples + 2 * i;
			__m256 factor = _mm256_broadcast_ss(&_coefficients[i]);
			((sums[v] = _mm256_fmadd_ps(_mm256_load_ps(base + stride + 8 * v), factor, sums[v])), ...);
			factor = _mm256_broadcast_ss(&_coefficients[i + 1]);
			((sums[v] = _mm256_fmadd_ps(_mm256_load_ps(base + 2 * stride + 8 * v), factor, sums[v])), ...);
			factor = _mm256_broadcast_ss(&_coefficients[i + 2]);
			((sums[v] = _mm256_fmadd_ps(_mm256_load_ps(base + 3 * stride + 8 * v), factor, sums[v])), ...);
			factor = _mm256_broadcast_ss(&_coefficients[i + 3]);
			((sums[v] = _mm256_fmadd_ps(_mm256_load_ps(base + 8 + 8 * v), factor, sums[v])), ...);
		}
		(_mm256_storeu_ps(output + 8 * v, sums[v]), ...);
	}

	size_t _length;
	base::AlignedBuffer<float> _coefficients;
	size_t _stride;
	base::AlignedBuffer<Complex> _copies;
};

// Multiplies spectra: the coefficients are cut into partitions as long as a block. The newest partition is calculated
// anew whenever samples come, so that nothing is delayed, however few they are.
class SpectralFir
{
public:
	SpectralFir(std::span<const std::complex<double>> response, size_t block)
		: _block(block), _partitions((response.size() + block - 1) / block), _fft(2 * block),
		  _responses(_partitions * 2 * block), _spectra(_partitions * 2 * block), _older(2 * block),
		  _input(2 * block), _work(2 * block)
	{
		for (size_t i = 0; i < response.size(); ++i)
			_responses[i / block * 2 * block + i % block] =
				Complex(response[i] / static_cast<double>(2 * block));
		for (size_t p = 0; p < _partitions; ++p)
			_fft.Forward(_responses.Span().subspan(p * 2 * block, 2 * block));
	}

	void Process(std::span<Complex> samples)
	{
		while (!samples.empty())
		{
			const size_t count = std::min(samples.size(), _block - _filled);
			std::copy_n(samples.data(), count, &_input[_block + _filled]);
			const std::span<Complex> newest = _spectra.Span().subspan(_newest * 2 * _block, 2 * _block);
			std::ranges::copy(_input.Span(), newest.begin());
			_fft.Forward(newest);
			for (size_t i = 0; i < 2 * _block; i += 4)
				MultiplyAddTo(&newest[i], &_responses[i], Float8::Load(&_older[i])).Store(&_work[i]);
			_fft.Inverse(_work.Span());
			std::copy_n(&_work[_block + _filled], count, samples.data());
			samples = samples.subspan(count);
			_filled += count;
			if (_filled == _block)
				FinishBlock();
		}
	}

private:
	static Float8 MultiplyAddTo(const Complex* a, const Complex* b, Float8 sum)
	{
		return sum + ComplexMultiply(Float8::Load(a), Float8::Load(b));
	}

	void FinishBlock()
	{
		std::copy_n(&_input[_block], _block, _input.Data());
		std::fill_n(&_input[_block], _block, 0.0f);
		_filled = 0;
		_newest = (_newest + _partitions - 1) % _partitions;
		_older.Clear();
		for (size_t p = 1; p < _partitions; ++p)
		{
			const Complex* const spectrum = &_spectra[(_newest + p) % _partitions * 2 * _block];
			const Complex* const response = &_responses[p * 2 * _block];
			for (size_t i = 0; i < 2 * _block; i += 4)
				MultiplyAddTo(spectrum + i, response + i, Float8::Load(&_older[i])).Store(&_older[i]);
		}
	}

	size_t _block;
	size_t _partitions;
	StockhamFft _fft;
	base::AlignedBuffer<Complex> _responses;
	base::AlignedBuffer<Complex> _spectra; // of the last blocks, the newest at _newest and the older ones after it
	size_t _newest = 0;
	base::AlignedBuffer<Complex> _older; // what the finished blocks add to the current one
	base::AlignedBuffer<Complex> _input; // the block before, and the current one as far as it is there
	size_t _filled = 0;
	base::AlignedBuffer<Complex> _work;
};

} // namespace variants
