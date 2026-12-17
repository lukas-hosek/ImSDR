// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <cstddef>
#include <cstdint>

#include <immintrin.h>

// The only file with SIMD intrinsics. It needs AVX2 and FMA, which every CPU that runs ImSDR has.
namespace base
{

// Eight floats, or four complex numbers as real, imaginary, real, ...
class Float8 final
{
public:
	static constexpr size_t kSize = 8;

	Float8() : _value(_mm256_setzero_ps()) {}
	explicit Float8(float everywhere) : _value(_mm256_set1_ps(everywhere)) {}
	explicit Float8(__m256 value) : _value(value) {}

	// No alignment needed
	static Float8 Load(const float* source) { return Float8(_mm256_loadu_ps(source)); }
	static Float8 Load(const std::complex<float>* source) { return Load(reinterpret_cast<const float*>(source)); }
	static Float8 Load(const int8_t* source) { return FromIntegers(_mm256_cvtepi8_epi32(LoadHalf(source))); }
	static Float8 Load(const uint8_t* source) { return FromIntegers(_mm256_cvtepu8_epi32(LoadHalf(source))); }

	static Float8 Load(const int16_t* source)
	{
		return FromIntegers(_mm256_cvtepi16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(source))));
	}

	void Store(float* destination) const { _mm256_storeu_ps(destination, _value); }
	void Store(std::complex<float>* destination) const { Store(reinterpret_cast<float*>(destination)); }

	// Rounded to the nearest integer; what doesn't fit gets the highest or lowest value
	void Store(int16_t* destination) const
	{
		const __m256i integers = _mm256_cvtps_epi32(_value);
		const __m128i packed = _mm_packs_epi32(_mm256_castsi256_si128(integers), _mm256_extracti128_si256(integers, 1));
		_mm_storeu_si128(reinterpret_cast<__m128i*>(destination), packed);
	}

	__m256 Value() const { return _value; }

	friend Float8 operator+(Float8 a, Float8 b) { return Float8(_mm256_add_ps(a._value, b._value)); }
	friend Float8 operator-(Float8 a, Float8 b) { return Float8(_mm256_sub_ps(a._value, b._value)); }
	friend Float8 operator*(Float8 a, Float8 b) { return Float8(_mm256_mul_ps(a._value, b._value)); }
	friend Float8 operator/(Float8 a, Float8 b) { return Float8(_mm256_div_ps(a._value, b._value)); }
	Float8& operator+=(Float8 other) { return *this = *this + other; }

	float Sum() const
	{
		const __m128 four = _mm_add_ps(_mm256_castps256_ps128(_value), _mm256_extractf128_ps(_value, 1));
		const __m128 two = _mm_add_ps(four, _mm_movehl_ps(four, four));
		return _mm_cvtss_f32(_mm_add_ss(two, _mm_movehdup_ps(two)));
	}

	// Adds up the four complex numbers
	std::complex<float> ComplexSum() const
	{
		const __m128 two = _mm_add_ps(_mm256_castps256_ps128(_value), _mm256_extractf128_ps(_value, 1));
		const __m128 one = _mm_add_ps(two, _mm_movehl_ps(two, two));
		return {_mm_cvtss_f32(one), _mm_cvtss_f32(_mm_movehdup_ps(one))};
	}

private:
	static __m128i LoadHalf(const void* source) { return _mm_loadl_epi64(static_cast<const __m128i*>(source)); }
	static Float8 FromIntegers(__m256i integers) { return Float8(_mm256_cvtepi32_ps(integers)); }

	__m256 _value;
};

// a * b + c, with one rounding
inline Float8 MultiplyAdd(Float8 a, Float8 b, Float8 c)
{
	return Float8(_mm256_fmadd_ps(a.Value(), b.Value(), c.Value()));
}

// Multiplies four pairs of complex numbers
inline Float8 ComplexMultiply(Float8 a, Float8 b)
{
	const __m256 crossed = _mm256_mul_ps(_mm256_permute_ps(a.Value(), 0b10110001), _mm256_movehdup_ps(b.Value()));
	return Float8(_mm256_fmaddsub_ps(a.Value(), _mm256_moveldup_ps(b.Value()), crossed));
}

// Exchanges the real and imaginary parts
inline Float8 SwapRealImaginary(Float8 value)
{
	return Float8(_mm256_permute_ps(value.Value(), 0b10110001));
}

// For the calling thread: numbers too small for the normal format become zero. Filters produce them as they fade out
// after a signal ends, and the CPU calculates with them many times slower.
inline void FlushTinyNumbersToZero()
{
	_MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
	_MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
}

} // namespace base
