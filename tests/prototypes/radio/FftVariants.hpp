// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// Transforms of complex floats, four at once
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"

#include <bit>
#include <complex>
#include <cstddef>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace variants
{

using base::Float8;
using Complex = std::complex<float>;

inline __m256 SwapPairs(__m256 value) { return _mm256_permute_ps(value, 0b10110001); }

// value * turn, whose real and imaginary parts are each repeated for both parts of a number
inline __m256 Turn(__m256 value, __m256 real, __m256 imaginary)
{
	return _mm256_fmaddsub_ps(value, real, _mm256_mul_ps(SwapPairs(value), imaginary));
}

// Stockham: every step writes to another buffer, already in the right order, so nothing has to be sorted. Radix 4,
// with a last step of radix 2 for odd powers of two.
class StockhamFft
{
public:
	explicit StockhamFft(size_t size) : _size(size), _work(size)
	{
		// For each step but the last: three turns for each of its butterflies. The first step does four butterflies at
		// once, so its turns are in vectors.
		for (size_t n = size, stride = 1; n >= 4; n /= 4, stride *= 4)
		{
			if (stride == 1)
			{
				for (size_t p = 0; p < n / 4; p += 4)
					for (size_t k = 1; k < 4; ++k)
					{
						for (size_t i = 0; i < 4; ++i)
							for (int twice = 0; twice < 2; ++twice)
								_first.push_back(TurnOf(k * (p + i), n).real());
						for (size_t i = 0; i < 4; ++i)
							for (int twice = 0; twice < 2; ++twice)
								_first.push_back(TurnOf(k * (p + i), n).imag());
					}
			}
			else
			{
				for (size_t p = 0; p < n / 4; ++p)
					for (size_t k = 1; k < 4; ++k)
					{
						_rest.push_back(TurnOf(k * p, n).real());
						_rest.push_back(TurnOf(k * p, n).imag());
					}
			}
		}
	}

	void Forward(std::span<Complex> values) { Transform<false>(values.data()); }
	void Inverse(std::span<Complex> values) { Transform<true>(values.data()); } // without the division by the size

private:
	static Complex TurnOf(size_t k, size_t n)
	{
		return Complex(std::polar(1.0, -2 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(n)));
	}

	template <bool kIsInverse>
	struct Butterfly
	{
		__m256 out0, out1, out2, out3;
		Butterfly(__m256 a, __m256 b, __m256 c, __m256 d)
		{
			const __m256 ac = _mm256_add_ps(a, c);
			const __m256 bd = _mm256_add_ps(b, d);
			const __m256 acMinus = _mm256_sub_ps(a, c);
			const __m256 bdTurned = SwapPairs(_mm256_sub_ps(b, d));
			out0 = _mm256_add_ps(ac, bd);
			out2 = _mm256_sub_ps(ac, bd);
			// -i * (re + i im) = im - i re: addsub subtracts from the real parts and adds to the imaginary ones
			const __m256 plusI = _mm256_addsub_ps(acMinus, bdTurned);
			const __m256 minusI =
				_mm256_fmsubadd_ps(acMinus, _mm256_set1_ps(1), bdTurned);
			out1 = kIsInverse ? plusI : minusI;
			out3 = kIsInverse ? minusI : plusI;
		}
	};

	template <bool kIsInverse>
	static __m256 TurnBy(__m256 value, __m256 real, __m256 imaginary)
	{
		if constexpr (kIsInverse)
			return _mm256_fmsubadd_ps(value, real, _mm256_mul_ps(SwapPairs(value), imaginary));
		else
			return Turn(value, real, imaginary);
	}

	template <bool kIsInverse>
	void Transform(Complex* values)
	{
		float* from = reinterpret_cast<float*>(values);
		float* to = reinterpret_cast<float*>(_work.Data());
		FirstStep<kIsInverse>(from, to);
		std::swap(from, to);
		const float* turns = _rest.data();
		size_t n = _size / 4;
		size_t stride = 4;
		for (; n >= 4; n /= 4, stride *= 4)
		{
			turns = Step<kIsInverse>(from, to, n, stride, turns);
			std::swap(from, to);
		}
		if (n == 2)
		{
			for (size_t q = 0; q < 2 * stride; q += 8)
			{
				const __m256 a = _mm256_loadu_ps(from + q);
				const __m256 b = _mm256_loadu_ps(from + 2 * stride + q);
				_mm256_storeu_ps(to + q, _mm256_add_ps(a, b));
				_mm256_storeu_ps(to + 2 * stride + q, _mm256_sub_ps(a, b));
			}
			std::swap(from, to);
		}
		if (from != reinterpret_cast<float*>(values))
			for (size_t i = 0; i < 2 * _size; i += 8)
				_mm256_storeu_ps(reinterpret_cast<float*>(values) + i, _mm256_loadu_ps(from + i));
	}

	template <bool kIsInverse>
	void FirstStep(const float* from, float* to) const
	{
		const size_t quarter = _size / 4;
		const float* turns = _first.data();
		for (size_t p = 0; p < quarter; p += 4, turns += 48)
		{
			const Butterfly<kIsInverse> b(_mm256_loadu_ps(from + 2 * p), _mm256_loadu_ps(from + 2 * (p + quarter)),
				_mm256_loadu_ps(from + 2 * (p + 2 * quarter)), _mm256_loadu_ps(from + 2 * (p + 3 * quarter)));
			const __m256 y1 = TurnBy<kIsInverse>(b.out1, _mm256_loadu_ps(turns), _mm256_loadu_ps(turns + 8));
			const __m256 y2 = TurnBy<kIsInverse>(b.out2, _mm256_loadu_ps(turns + 16), _mm256_loadu_ps(turns + 24));
			const __m256 y3 = TurnBy<kIsInverse>(b.out3, _mm256_loadu_ps(turns + 32), _mm256_loadu_ps(turns + 40));
			// Rows to columns
			const __m256d r0 = _mm256_castps_pd(b.out0);
			const __m256d r1 = _mm256_castps_pd(y1);
			const __m256d r2 = _mm256_castps_pd(y2);
			const __m256d r3 = _mm256_castps_pd(y3);
			const __m256d low01 = _mm256_unpacklo_pd(r0, r1);
			const __m256d high01 = _mm256_unpackhi_pd(r0, r1);
			const __m256d low23 = _mm256_unpacklo_pd(r2, r3);
			const __m256d high23 = _mm256_unpackhi_pd(r2, r3);
			float* const out = to + 8 * p;
			_mm256_storeu_ps(out, _mm256_castpd_ps(_mm256_permute2f128_pd(low01, low23, 0x20)));
			_mm256_storeu_ps(out + 8, _mm256_castpd_ps(_mm256_permute2f128_pd(high01, high23, 0x20)));
			_mm256_storeu_ps(out + 16, _mm256_castpd_ps(_mm256_permute2f128_pd(low01, low23, 0x31)));
			_mm256_storeu_ps(out + 24, _mm256_castpd_ps(_mm256_permute2f128_pd(high01, high23, 0x31)));
		}
	}

	template <bool kIsInverse>
	static const float* Step(const float* from, float* to, size_t n, size_t stride, const float* turns)
	{
		const size_t quarter = n / 4;
		for (size_t p = 0; p < quarter; ++p, turns += 6)
		{
			const float* const a = from + 2 * stride * p;
			const float* const b = a + 2 * stride * quarter;
			const float* const c = b + 2 * stride * quarter;
			const float* const d = c + 2 * stride * quarter;
			float* const out0 = to + 8 * stride * p;
			float* const out1 = out0 + 2 * stride;
			float* const out2 = out1 + 2 * stride;
			float* const out3 = out2 + 2 * stride;
			const __m256 real1 = _mm256_broadcast_ss(turns);
			const __m256 imaginary1 = _mm256_broadcast_ss(turns + 1);
			const __m256 real2 = _mm256_broadcast_ss(turns + 2);
			const __m256 imaginary2 = _mm256_broadcast_ss(turns + 3);
			const __m256 real3 = _mm256_broadcast_ss(turns + 4);
			const __m256 imaginary3 = _mm256_broadcast_ss(turns + 5);
			for (size_t q = 0; q < 2 * stride; q += 8)
			{
				const Butterfly<kIsInverse> y(_mm256_loadu_ps(a + q), _mm256_loadu_ps(b + q), _mm256_loadu_ps(c + q),
					_mm256_loadu_ps(d + q));
				_mm256_storeu_ps(out0 + q, y.out0);
				_mm256_storeu_ps(out1 + q, TurnBy<kIsInverse>(y.out1, real1, imaginary1));
				_mm256_storeu_ps(out2 + q, TurnBy<kIsInverse>(y.out2, real2, imaginary2));
				_mm256_storeu_ps(out3 + q, TurnBy<kIsInverse>(y.out3, real3, imaginary3));
			}
		}
		return turns;
	}

	size_t _size;
	base::AlignedBuffer<Complex> _work;
	std::vector<float> _first;
	std::vector<float> _rest;
};

} // namespace variants
