// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <algorithm>
#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <utility>

#include <immintrin.h>

// The only file with SIMD intrinsics. It needs AVX2 and FMA, which every CPU that runs ImSDR has.
namespace base
{

// Eight floats, or four complex numbers as real, imaginary, real, ...
class Float8 final
{
public:
	static constexpr size_t kSize = 8;
	static constexpr size_t kComplexSize = kSize / 2; // complex numbers of float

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

	// For a vector that is multiplied more than once: GCC would load it again for each of the multiplications
	static Float8 LoadOnce(const std::complex<float>* source)
	{
		__m256 value = _mm256_loadu_ps(reinterpret_cast<const float*>(source));
#ifdef __GNUC__
		__asm__("" : "+x"(value));
#endif
		return Float8(value);
	}

	// Four numbers, each twice in a row: what four complex numbers are multiplied by
	static Float8 RepeatPairs(const float* source)
	{
		const __m128 four = _mm_loadu_ps(source);
		return Float8(_mm256_setr_m128(_mm_unpacklo_ps(four, four), _mm_unpackhi_ps(four, four)));
	}

	// The same complex number four times
	static Float8 Repeat(std::complex<float> value)
	{
		return Float8(_mm256_setr_ps(value.real(), value.imag(), value.real(), value.imag(), value.real(), value.imag(),
			value.real(), value.imag()));
	}

	void Store(float* destination) const { _mm256_storeu_ps(destination, _value); }
	void Store(std::complex<float>* destination) const { Store(reinterpret_cast<float*>(destination)); }

	// Rounded to the nearest integer; what doesn't fit gets the highest or lowest value
	void Store(int16_t* destination) const
	{
		// The conversion turns everything that doesn't fit into 32 bits into the lowest value
		const __m256i integers = _mm256_cvtps_epi32(_mm256_min_ps(_value, _mm256_set1_ps(32767)));
		const __m128i packed = _mm_packs_epi32(_mm256_castsi256_si128(integers), _mm256_extracti128_si256(integers, 1));
		_mm_storeu_si128(reinterpret_cast<__m128i*>(destination), packed);
	}

	__m256 Value() const { return _value; }

	friend Float8 operator+(Float8 a, Float8 b) { return Float8(_mm256_add_ps(a._value, b._value)); }
	friend Float8 operator-(Float8 a, Float8 b) { return Float8(_mm256_sub_ps(a._value, b._value)); }
	friend Float8 operator*(Float8 a, Float8 b) { return Float8(_mm256_mul_ps(a._value, b._value)); }
	friend Float8 operator/(Float8 a, Float8 b) { return Float8(_mm256_div_ps(a._value, b._value)); }
	Float8& operator+=(Float8 other) { return *this = *this + other; }

	// Of each pair of elements the higher one
	friend Float8 Max(Float8 a, Float8 b) { return Float8(_mm256_max_ps(a._value, b._value)); }
	// Of each pair of elements the lower one
	friend Float8 Min(Float8 a, Float8 b) { return Float8(_mm256_min_ps(a._value, b._value)); }
	// Without the sign
	friend Float8 Abs(Float8 value) { return Float8(_mm256_andnot_ps(_mm256_set1_ps(-0.0f), value._value)); }

	// Puts 0 in place of elements that are further than limit from 0, or no numbers at all
	friend Float8 DropBeyond(Float8 value, Float8 limit)
	{
		return Float8(_mm256_and_ps(value._value, _mm256_cmp_ps(Abs(value)._value, limit._value, _CMP_LE_OQ)));
	}

	// For each element: value where a is higher than b, and otherwise the other one
	friend Float8 WhereHigher(Float8 a, Float8 b, Float8 value, Float8 otherwise)
	{
		return Float8(_mm256_blendv_ps(otherwise._value, value._value, _mm256_cmp_ps(a._value, b._value, _CMP_GT_OQ)));
	}
	// Bit i is 1 where element i of a is higher than that of b
	friend uint32_t HigherBits(Float8 a, Float8 b)
	{
		return static_cast<uint32_t>(_mm256_movemask_ps(_mm256_cmp_ps(a._value, b._value, _CMP_GT_OQ)));
	}
	friend Float8 Sqrt(Float8 value) { return Float8(_mm256_sqrt_ps(value._value)); }

	float HighestElement() const
	{
		const __m128 four = _mm_max_ps(_mm256_castps256_ps128(_value), _mm256_extractf128_ps(_value, 1));
		const __m128 two = _mm_max_ps(four, _mm_movehl_ps(four, four));
		return _mm_cvtss_f32(_mm_max_ss(two, _mm_movehdup_ps(two)));
	}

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

// a * b - c, with one rounding
inline Float8 MultiplySubtract(Float8 a, Float8 b, Float8 c)
{
	return Float8(_mm256_fmsub_ps(a.Value(), b.Value(), c.Value()));
}

// c - a * b, with one rounding
inline Float8 SubtractProduct(Float8 a, Float8 b, Float8 c)
{
	return Float8(_mm256_fnmadd_ps(a.Value(), b.Value(), c.Value()));
}

// 1 / sqrt(value), exact to 3e-7, in a fraction of the time that a root and a division take
inline Float8 InverseSqrt(Float8 value)
{
	const Float8 rough(_mm256_rsqrt_ps(value.Value()));
	return rough * SubtractProduct(value * Float8(0.5f), rough * rough, Float8(1.5f));
}

// 1 / value, in the same way
inline Float8 Reciprocal(Float8 value)
{
	const Float8 rough(_mm256_rcp_ps(value.Value()));
	return rough * SubtractProduct(value, rough, Float8(2));
}

// Turns value into its opposite where signs is negative
inline Float8 FlipWhereNegative(Float8 value, Float8 signs)
{
	return Float8(_mm256_xor_ps(value.Value(), _mm256_and_ps(signs.Value(), _mm256_set1_ps(-0.0f))));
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

// Multiplies four complex numbers by real + i * imaginary, which have each part twice in a row. That saves shuffling
// where the same factors are used again and again.
inline Float8 ComplexMultiply(Float8 value, Float8 real, Float8 imaginary)
{
	return Float8(
		_mm256_fmaddsub_ps(value.Value(), real.Value(), (SwapRealImaginary(value) * imaginary).Value()));
}

// The same by real - i * imaginary
inline Float8 ComplexMultiplyConjugate(Float8 value, Float8 real, Float8 imaginary)
{
	return Float8(
		_mm256_fmsubadd_ps(value.Value(), real.Value(), (SwapRealImaginary(value) * imaginary).Value()));
}

// a + i * b, for four pairs of complex numbers
inline Float8 AddTimesI(Float8 a, Float8 b)
{
	return Float8(_mm256_addsub_ps(a.Value(), SwapRealImaginary(b).Value()));
}

// a - i * b
inline Float8 SubtractTimesI(Float8 a, Float8 b)
{
	return Float8(_mm256_fmsubadd_ps(a.Value(), _mm256_set1_ps(1), SwapRealImaginary(b).Value()));
}

// Each half gets the sums of the two pairs of neighbours in that half of a, and then of those in b
inline Float8 AddNeighbours(Float8 a, Float8 b) { return Float8(_mm256_hadd_ps(a.Value(), b.Value())); }

// The sum of the two halves of a, and then that of b
inline Float8 AddHalves(Float8 a, Float8 b)
{
	return Float8(_mm256_permute2f128_ps(a.Value(), b.Value(), 0x20))
		+ Float8(_mm256_permute2f128_ps(a.Value(), b.Value(), 0x31));
}

// Four complex numbers: the sum of those in a, that of those in b, and so on
inline Float8 ComplexSums(Float8 a, Float8 b, Float8 c, Float8 d)
{
	const auto addNeighbours = [](Float8 x, Float8 y)
	{
		const __m256d first = _mm256_castps_pd(x.Value());
		const __m256d second = _mm256_castps_pd(y.Value());
		return Float8(_mm256_castpd_ps(_mm256_unpacklo_pd(first, second)))
			+ Float8(_mm256_castpd_ps(_mm256_unpackhi_pd(first, second)));
	};
	return AddHalves(addNeighbours(a, b), addNeighbours(c, d));
}

// Exchanges rows and columns of 4 x 4 complex numbers
inline void TransposeComplex(Float8& a, Float8& b, Float8& c, Float8& d)
{
	const __m256d row0 = _mm256_castps_pd(a.Value());
	const __m256d row1 = _mm256_castps_pd(b.Value());
	const __m256d row2 = _mm256_castps_pd(c.Value());
	const __m256d row3 = _mm256_castps_pd(d.Value());
	const __m256d even01 = _mm256_unpacklo_pd(row0, row1);
	const __m256d odd01 = _mm256_unpackhi_pd(row0, row1);
	const __m256d even23 = _mm256_unpacklo_pd(row2, row3);
	const __m256d odd23 = _mm256_unpackhi_pd(row2, row3);
	a = Float8(_mm256_castpd_ps(_mm256_permute2f128_pd(even01, even23, 0x20)));
	b = Float8(_mm256_castpd_ps(_mm256_permute2f128_pd(odd01, odd23, 0x20)));
	c = Float8(_mm256_castpd_ps(_mm256_permute2f128_pd(even01, even23, 0x31)));
	d = Float8(_mm256_castpd_ps(_mm256_permute2f128_pd(odd01, odd23, 0x31)));
}

// Eight complex numbers in two vectors: splits them into those at even and those at odd positions
inline std::pair<Float8, Float8> SplitEvenOdd(Float8 first, Float8 second)
{
	const __m256d a = _mm256_castps_pd(first.Value());
	const __m256d b = _mm256_castps_pd(second.Value());
	// The unpack instructions work on each half of the vectors, so the result has to be put in order
	const __m256d even = _mm256_permute4x64_pd(_mm256_unpacklo_pd(a, b), 0b11011000);
	const __m256d odd = _mm256_permute4x64_pd(_mm256_unpackhi_pd(a, b), 0b11011000);
	return {Float8(_mm256_castpd_ps(even)), Float8(_mm256_castpd_ps(odd))};
}

// Eight complex numbers in two vectors: splits them into their real and their imaginary parts
inline std::pair<Float8, Float8> SplitRealImaginary(Float8 first, Float8 second)
{
	const auto inOrder = [](__m256 value)
	{
		return Float8(_mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(value), 0b11011000)));
	};
	return {inOrder(_mm256_shuffle_ps(first.Value(), second.Value(), 0b10001000)),
		inOrder(_mm256_shuffle_ps(first.Value(), second.Value(), 0b11011101))};
}

// The same, but the parts of the third and fourth number change places with those of the fifth and sixth. That takes
// half as many instructions, for uses where the order doesn't matter.
inline std::pair<Float8, Float8> SplitRealImaginaryUnordered(Float8 first, Float8 second)
{
	return {Float8(_mm256_shuffle_ps(first.Value(), second.Value(), 0b10001000)),
		Float8(_mm256_shuffle_ps(first.Value(), second.Value(), 0b11011101))};
}

// The other way round, in order: eight complex numbers in two vectors
inline std::pair<Float8, Float8> JoinRealImaginary(Float8 real, Float8 imaginary)
{
	const __m256 outer = _mm256_unpacklo_ps(real.Value(), imaginary.Value());
	const __m256 inner = _mm256_unpackhi_ps(real.Value(), imaginary.Value());
	return {Float8(_mm256_permute2f128_ps(outer, inner, 0x20)), Float8(_mm256_permute2f128_ps(outer, inner, 0x31))};
}

// The powers, |z|², of eight complex numbers in two vectors
inline Float8 ComplexPowers(Float8 first, Float8 second)
{
	const __m256d powers = _mm256_castps_pd(AddNeighbours(first * first, second * second).Value());
	return Float8(_mm256_castpd_ps(_mm256_permute4x64_pd(powers, 0b11011000)));
}

// The angle of eight complex numbers, from -pi to pi. Exact to 4e-7, and 0 for a number that is 0.
inline Float8 Angle(Float8 real, Float8 imaginary)
{
	const __m256 signBit = _mm256_set1_ps(-0.0f);
	const Float8 absoluteReal = Abs(real);
	const Float8 absoluteImaginary = Abs(imaginary);
	const Float8 larger = Max(absoluteReal, absoluteImaginary);
	constexpr float kSmallestNumber = 1.1754944e-38f;
	const Float8 ratio = Min(absoluteReal, absoluteImaginary) / Max(larger, Float8(kSmallestNumber));

	// The arctangent from 0 to 1 as a polynomial, fitted for the lowest error
	const Float8 square = ratio * ratio;
	Float8 polynomial(-0.004054567119f);
	for (const float coefficient : {0.02186295773f, -0.05591232695f, 0.09642197381f, -0.1390862959f, 0.1994656567f,
			-0.3332986079f, 0.9999993356f})
		polynomial = MultiplyAdd(polynomial, square, Float8(coefficient));
	const Float8 angle = polynomial * ratio;

	// So far it is the angle to the nearest axis, as if both parts were positive
	const __m256 isSteep = _mm256_cmp_ps(absoluteImaginary.Value(), absoluteReal.Value(), _CMP_GT_OQ);
	const __m256 isLeft = _mm256_cmp_ps(real.Value(), _mm256_setzero_ps(), _CMP_LT_OQ);
	const Float8 fromRight(
		_mm256_blendv_ps(angle.Value(), (Float8(std::numbers::pi_v<float> / 2) - angle).Value(), isSteep));
	const Float8 upper(
		_mm256_blendv_ps(fromRight.Value(), (Float8(std::numbers::pi_v<float>) - fromRight).Value(), isLeft));
	return Float8(_mm256_or_ps(upper.Value(), _mm256_and_ps(imaginary.Value(), signBit)));
}

// The values of a function at eight positions, from 0 on. table: its values at whole numbers, one more than the highest
// position. Between them, it is taken as a line.
inline Float8 LookUpBetween(const float* table, Float8 positions)
{
	const __m256i indices = _mm256_cvttps_epi32(positions.Value());
	const Float8 before(_mm256_i32gather_ps(table, indices, sizeof(float)));
	const Float8 after(_mm256_i32gather_ps(table + 1, indices, sizeof(float)));
	return MultiplyAdd(after - before, positions - Float8(_mm256_cvtepi32_ps(indices)), before);
}

// For the calling thread: numbers too small for the normal format become zero. Filters produce them as they fade out
// after a signal ends, and the CPU calculates with them many times slower.
inline void FlushTinyNumbersToZero()
{
	_MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
	_MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
}

// Eight 32-bit integers
class Ints8 final
{
public:
	static constexpr size_t kSize = 8;

	Ints8() : _value(_mm256_setzero_si256()) {}
	explicit Ints8(int32_t everywhere) : _value(_mm256_set1_epi32(everywhere)) {}
	explicit Ints8(__m256i value) : _value(value) {}

	__m256i Value() const { return _value; }

	friend Ints8 operator+(Ints8 a, Ints8 b) { return Ints8(_mm256_add_epi32(a._value, b._value)); }
	Ints8& operator+=(Ints8 other) { return *this = *this + other; }

	// Divides by a power of two, and rounds down
	Ints8 ShiftDown(int bits) const { return Ints8(_mm256_srai_epi32(_value, bits)); }

	int64_t Sum() const
	{
		const __m256i four = _mm256_add_epi64(_mm256_cvtepi32_epi64(_mm256_castsi256_si128(_value)),
			_mm256_cvtepi32_epi64(_mm256_extracti128_si256(_value, 1)));
		const __m128i two = _mm_add_epi64(_mm256_castsi256_si128(four), _mm256_extracti128_si256(four, 1));
		return _mm_cvtsi128_si64(_mm_add_epi64(two, _mm_unpackhi_epi64(two, two)));
	}

private:
	__m256i _value;
};

// Sixteen 16-bit integers, or eight pairs of them
class Shorts16 final
{
public:
	static constexpr size_t kSize = 16;
	static constexpr size_t kPairs = kSize / 2;

	Shorts16() : _value(_mm256_setzero_si256()) {}
	explicit Shorts16(int16_t everywhere) : _value(_mm256_set1_epi16(everywhere)) {}
	explicit Shorts16(__m256i value) : _value(value) {}

	// No alignment needed
	static Shorts16 Load(const int16_t* source)
	{
		return Shorts16(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(source)));
	}

	// The same pair eight times
	static Shorts16 RepeatPair(const int16_t* source)
	{
		int32_t pair;
		std::memcpy(&pair, source, sizeof(pair));
		return Shorts16(_mm256_set1_epi32(pair));
	}

	// -1 for each bit that is a 1, and 1 for one that is a 0. The first element is for the highest bit.
	static Shorts16 SignsOfBits(uint16_t bits)
	{
		const __m256i places = _mm256_setr_epi16(static_cast<int16_t>(0x8000), 0x4000, 0x2000, 0x1000, 0x800, 0x400,
			0x200, 0x100, 0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1);
		const __m256i chosen = _mm256_and_si256(_mm256_set1_epi16(static_cast<int16_t>(bits)), places);
		return Shorts16(_mm256_or_si256(_mm256_cmpeq_epi16(chosen, places), _mm256_set1_epi16(1)));
	}

	// 16 numbers without a sign that have 12 bits each, from kPacked12Bytes. They are a stream of bits, the highest one
	// first, in 32-bit words whose lowest byte comes first.
	static constexpr size_t kPacked12Bytes = 24;
	static Shorts16 LoadPacked12(const std::byte* source)
	{
		// Each half gets 16 bytes and needs 12: the lower one its first, the upper one its last
		const __m256i bytes =
			_mm256_inserti128_si256(_mm256_castsi128_si256(LoadHalf(source)), LoadHalf(source + 8), 1);
		alignas(32) static constexpr std::array<uint8_t, 2 * kSize> kPlaces = []
		{
			std::array<uint8_t, 2 * kSize> places;
			for (size_t i = 0; i < kSize; ++i)
			{
				const size_t firstByte = 12 * (i % 8) / 8; // in the stream, the one with the number's highest bits
				const size_t start = i < 8 ? 0 : 4;
				places[2 * i] = static_cast<uint8_t>(start + ((firstByte + 1) ^ 3));
				places[2 * i + 1] = static_cast<uint8_t>(start + (firstByte ^ 3));
			}
			return places;
		}();
		const __m256i both =
			_mm256_shuffle_epi8(bytes, _mm256_load_si256(reinterpret_cast<const __m256i*>(kPlaces.data())));
		// Now those at even places are in the upper 12 of their 16 bits, and the others in the lower 12
		const __m256i aligned = _mm256_blend_epi16(both, _mm256_srli_epi16(both, 4), 0b01010101);
		return Shorts16(_mm256_and_si256(aligned, _mm256_set1_epi16(0xfff)));
	}

	void Store(int16_t* destination) const
	{
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(destination), _value);
	}

	__m256i Value() const { return _value; }

	// What doesn't fit into 16 bits loses its upper ones
	friend Shorts16 operator+(Shorts16 a, Shorts16 b) { return Shorts16(_mm256_add_epi16(a._value, b._value)); }
	friend Shorts16 operator-(Shorts16 a, Shorts16 b) { return Shorts16(_mm256_sub_epi16(a._value, b._value)); }
	Shorts16 ShiftUp(int bits) const { return Shorts16(_mm256_slli_epi16(_value, bits)); }
	// Divides by a power of two, and rounds down
	Shorts16 ShiftDown(int bits) const { return Shorts16(_mm256_srai_epi16(_value, bits)); }
	// Changes the sign of the elements where the one of signs is negative
	Shorts16 WithSigns(Shorts16 signs) const { return Shorts16(_mm256_sign_epi16(_value, signs._value)); }

	// a - b. What doesn't fit into 16 bits gets the highest or lowest value.
	friend Shorts16 SubtractLimited(Shorts16 a, Shorts16 b)
	{
		return Shorts16(_mm256_subs_epi16(a._value, b._value));
	}

	// a + b, limited in the same way
	friend Shorts16 AddLimited(Shorts16 a, Shorts16 b) { return Shorts16(_mm256_adds_epi16(a._value, b._value)); }

	// For each element -1 where a is higher than b, and otherwise 0
	friend Shorts16 IsHigher(Shorts16 a, Shorts16 b) { return Shorts16(_mm256_cmpgt_epi16(a._value, b._value)); }
	// Of each pair of elements the higher one
	friend Shorts16 Max(Shorts16 a, Shorts16 b) { return Shorts16(_mm256_max_epi16(a._value, b._value)); }
	// Without the sign. The lowest value stays as it is, as its opposite doesn't fit.
	friend Shorts16 Abs(Shorts16 value) { return Shorts16(_mm256_abs_epi16(value._value)); }

	int16_t HighestElement() const
	{
		alignas(32) std::array<int16_t, kSize> elements;
		_mm256_store_si256(reinterpret_cast<__m256i*>(elements.data()), _value);
		return *std::max_element(elements.begin(), elements.end());
	}

private:
	static __m128i LoadHalf(const std::byte* source)
	{
		return _mm_loadu_si128(reinterpret_cast<const __m128i*>(source));
	}

	__m256i _value;
};

// Each pair is a complex number, which is multiplied by i
inline Shorts16 TimesI(Shorts16 value)
{
	const __m256i swapped = _mm256_or_si256(_mm256_slli_epi32(value.Value(), 16), _mm256_srli_epi32(value.Value(), 16));
	return Shorts16(_mm256_sign_epi16(swapped, _mm256_set1_epi32(0x0001ffff)));
}

// Multiplies element by element, and adds up the two products of each pair
inline Ints8 MultiplyAddPairs(Shorts16 a, Shorts16 b)
{
	return Ints8(_mm256_madd_epi16(a.Value(), b.Value()));
}

inline Float8 ToFloats(Ints8 value) { return Float8(_mm256_cvtepi32_ps(value.Value())); }

// New pairs from the first numbers of those in a and in b
inline Shorts16 JoinFirst(Shorts16 a, Shorts16 b)
{
	return Shorts16(_mm256_blend_epi16(a.Value(), _mm256_slli_epi32(b.Value(), 16), 0b10101010));
}

// New pairs from numbers of 32 bits, which get the highest or lowest value if they don't fit into 16, and the second
// numbers of the pairs in b
inline Shorts16 JoinSecond(Ints8 a, Shorts16 b)
{
	const __m256i limited =
		_mm256_max_epi32(_mm256_min_epi32(a.Value(), _mm256_set1_epi32(32767)), _mm256_set1_epi32(-32768));
	return Shorts16(_mm256_blend_epi16(limited, b.Value(), 0b10101010));
}

// 32 numbers in two vectors: those of a and of b in turns
inline std::pair<Shorts16, Shorts16> Interleave(Shorts16 a, Shorts16 b)
{
	const __m256i outer = _mm256_unpacklo_epi16(a.Value(), b.Value());
	const __m256i inner = _mm256_unpackhi_epi16(a.Value(), b.Value());
	return {Shorts16(_mm256_permute2x128_si256(outer, inner, 0x20)),
		Shorts16(_mm256_permute2x128_si256(outer, inner, 0x31))};
}

// The signs of 32 numbers: 1 where one is negative. The first one of a is the lowest bit, and the last one of b the
// highest.
inline uint32_t TopBits(Shorts16 a, Shorts16 b)
{
	const __m256i bytes = _mm256_permute4x64_epi64(_mm256_packs_epi16(a.Value(), b.Value()), 0b11011000);
	return static_cast<uint32_t>(_mm256_movemask_epi8(bytes));
}

// Exchanges rows and columns of 8 x 8 pairs
inline void TransposePairs(std::array<Shorts16, 8>& rows)
{
	const auto low32 = [](__m256i a, __m256i b) { return _mm256_unpacklo_epi32(a, b); };
	const auto high32 = [](__m256i a, __m256i b) { return _mm256_unpackhi_epi32(a, b); };
	const auto low64 = [](__m256i a, __m256i b) { return _mm256_unpacklo_epi64(a, b); };
	const auto high64 = [](__m256i a, __m256i b) { return _mm256_unpackhi_epi64(a, b); };
	const __m256i a0 = low32(rows[0].Value(), rows[1].Value());
	const __m256i a1 = high32(rows[0].Value(), rows[1].Value());
	const __m256i a2 = low32(rows[2].Value(), rows[3].Value());
	const __m256i a3 = high32(rows[2].Value(), rows[3].Value());
	const __m256i a4 = low32(rows[4].Value(), rows[5].Value());
	const __m256i a5 = high32(rows[4].Value(), rows[5].Value());
	const __m256i a6 = low32(rows[6].Value(), rows[7].Value());
	const __m256i a7 = high32(rows[6].Value(), rows[7].Value());
	// Each half of the next vectors has a half of a column
	const auto setColumns = [&rows](size_t i, __m256i upper, __m256i lower)
	{
		rows[i] = Shorts16(_mm256_permute2x128_si256(upper, lower, 0x20));
		rows[i + 4] = Shorts16(_mm256_permute2x128_si256(upper, lower, 0x31));
	};
	setColumns(0, low64(a0, a2), low64(a4, a6));
	setColumns(1, high64(a0, a2), high64(a4, a6));
	setColumns(2, low64(a1, a3), low64(a5, a7));
	setColumns(3, high64(a1, a3), high64(a5, a7));
}

// 32 bytes, such as samples in the format of a receiver, or elements of a finite field
class Bytes32 final
{
public:
	static constexpr size_t kSize = 32;

	Bytes32() : _value(_mm256_setzero_si256()) {}
	explicit Bytes32(uint8_t everywhere) : _value(_mm256_set1_epi8(static_cast<char>(everywhere))) {}

	// No alignment needed
	static Bytes32 Load(const std::byte* source)
	{
		return Bytes32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(source)));
	}
	static Bytes32 Load(const uint8_t* source) { return Load(reinterpret_cast<const std::byte*>(source)); }
	// The same 16 bytes in both halves
	static Bytes32 LoadTwice(const uint8_t* source)
	{
		return Bytes32(_mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i*>(source))));
	}
	void Store(std::byte* destination) const
	{
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(destination), _value);
	}
	void Store(uint8_t* destination) const { Store(reinterpret_cast<std::byte*>(destination)); }

	friend Bytes32 operator^(Bytes32 a, Bytes32 b) { return Bytes32(_mm256_xor_si256(a._value, b._value)); }
	friend Bytes32 operator&(Bytes32 a, Bytes32 b) { return Bytes32(_mm256_and_si256(a._value, b._value)); }
	bool IsZero() const { return _mm256_testz_si256(_value, _value) != 0; }

	// Every byte moved up by one bit, without its highest one
	Bytes32 ShiftedUp() const { return Bytes32(_mm256_add_epi8(_value, _value)); }
	// value where the highest bit of selector is a 1, and otherwise 0
	friend Bytes32 WhereTopBit(Bytes32 selector, Bytes32 value)
	{
		return Bytes32(_mm256_blendv_epi8(_mm256_setzero_si256(), value._value, selector._value));
	}
	// The sum, by XOR, of what two tables from LoadTwice() have for the lower and for the upper 4 bits of each byte.
	// This calculates any function of bytes for which f(a ^ b) = f(a) ^ f(b).
	friend Bytes32 LookUpHalves(Bytes32 bytes, Bytes32 lowerTable, Bytes32 upperTable)
	{
		const __m256i four = _mm256_set1_epi8(0x0f);
		const __m256i lower = _mm256_and_si256(bytes._value, four);
		const __m256i upper = _mm256_and_si256(_mm256_srli_epi16(bytes._value, 4), four);
		return Bytes32(_mm256_xor_si256(_mm256_shuffle_epi8(lowerTable._value, lower),
			_mm256_shuffle_epi8(upperTable._value, upper)));
	}
	// Bit i is 1 if byte i is 0
	uint32_t Zeros() const
	{
		return static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(_value, _mm256_setzero_si256())));
	}

	// Exchanges the neighbours in each pair of fields, such as I and Q. A field has 1, 2 or 4 bytes.
	template <size_t FieldBytes>
	Bytes32 SwapNeighbours() const
	{
		static_assert(FieldBytes == 1 || FieldBytes == 2 || FieldBytes == 4);
		// Each byte comes from the place that differs in the bit of the field's size, which is always in its own half
		alignas(32) static constexpr std::array<uint8_t, kSize> kPlaces = []
		{
			std::array<uint8_t, kSize> places;
			for (size_t i = 0; i < kSize; ++i)
				places[i] = static_cast<uint8_t>((i % 16) ^ FieldBytes);
			return places;
		}();
		return Bytes32(
			_mm256_shuffle_epi8(_value, _mm256_load_si256(reinterpret_cast<const __m256i*>(kPlaces.data()))));
	}

private:
	explicit Bytes32(__m256i value) : _value(value) {}

	__m256i _value;
};

} // namespace base
