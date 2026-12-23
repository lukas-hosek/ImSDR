// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Hotspot 1: variants of the conversion from real samples to IQ. See run.sh.

#include "Harness.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"
#include "dsp/RealToIqConverter.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <fftw3.h>
#include <memory>
#include <random>
#include <span>

using base::Float8;
using Input = std::span<const int16_t>;

constexpr int kTaps = 56;
constexpr size_t kEvenHistory = 2 * kTaps - 1;

static std::vector<float> Coefficients()
{
	std::vector<float> coefficients = dsp::DesignHalfband(0.95 / 4, 86);
	for (float& coefficient : coefficients)
		coefficient *= 2;
	return coefficients;
}

struct Converter
{
	virtual ~Converter() = default;
	virtual void Process(Input input, int16_t* output) = 0;
};

// The code as it was: one vector of results at a time
struct Baseline : Converter
{
	explicit Baseline(size_t maxInput) : coefficients(Coefficients())
	{
		even.Reset(kEvenHistory + maxInput / 2);
		odd.Reset(kTaps + maxInput / 2);
	}
	void Split(Input input)
	{
		static constexpr std::array<float, 8> kShift = {0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, -0.5f};
		const Float8 shift = Float8::Load(kShift.data());
		float* e = &even[kEvenHistory];
		float* o = &odd[kTaps];
		for (size_t i = 0; i < input.size(); i += 16, e += 8, o += 8)
		{
			const auto [a, b] = base::SplitRealImaginary(Float8::Load(&input[i]) * shift,
				Float8::Load(&input[i + 8]) * shift);
			a.Store(e);
			b.Store(o);
		}
	}
	void DropUsed(size_t count)
	{
		std::copy_n(even.Data() + count, kEvenHistory, even.Data());
		std::copy_n(odd.Data() + count, kTaps, odd.Data());
	}
	void StoreIq(Float8 real, size_t i, int16_t* output) const
	{
		const auto [first, second] = base::JoinRealImaginary(real, Float8::Load(&odd[i]));
		first.Store(output + 2 * i);
		second.Store(output + 2 * i + 8);
	}
	void FilterOne(size_t i, int16_t* output) const
	{
		const float* const middle = &even[i + coefficients.size()];
		Float8 real;
		for (size_t k = 0; k < coefficients.size(); ++k)
			real = MultiplyAdd(Float8::Load(middle - 1 - k) + Float8::Load(middle + k), Float8(coefficients[k]), real);
		StoreIq(real, i, output);
	}
	void Process(Input input, int16_t* output) override
	{
		Split(input);
		for (size_t i = 0; i < input.size() / 2; i += 8)
			FilterOne(i, output);
		DropUsed(input.size() / 2);
	}

	std::vector<float> coefficients;
	base::AlignedBuffer<float> even;
	base::AlignedBuffer<float> odd;
};

// Several vectors of results side by side. Chunk: so many input samples at a time go through all steps, so that they
// stay in the L1 cache; 0 is everything at once.
template <int Vectors, size_t Chunk>
struct SideBySide final : Baseline
{
	explicit SideBySide(size_t maxInput) : Baseline(Chunk ? Chunk : maxInput) {}

	__attribute__((always_inline)) void FilterMany(size_t i, int16_t* output) const
	{
		const float* const middle = &even[i + kTaps];
		std::array<__m256, Vectors> real;
		real.fill(_mm256_setzero_ps());
		for (int k = 0; k < kTaps; ++k)
		{
			const __m256 coefficient = _mm256_broadcast_ss(&coefficients[static_cast<size_t>(k)]);
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
			{
				const __m256 pair = _mm256_add_ps(_mm256_loadu_ps(middle - 1 - k + 8 * v),
					_mm256_loadu_ps(middle + k + 8 * v));
				real[v] = _mm256_fmadd_ps(pair, coefficient, real[v]);
			}
		}
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			StoreIq(Float8(real[v]), i + 8 * static_cast<size_t>(v), output);
	}
	void ProcessChunk(Input input, int16_t* output)
	{
		Split(input);
		const size_t count = input.size() / 2;
		size_t i = 0;
		for (; i + 8 * Vectors <= count; i += 8 * Vectors)
			FilterMany(i, output);
		for (; i < count; i += 8)
			FilterOne(i, output);
		DropUsed(count);
	}
	void Process(Input input, int16_t* output) override
	{
		const size_t step = Chunk ? Chunk : input.size();
		for (size_t start = 0; start < input.size(); start += step)
			ProcessChunk(input.subspan(start, std::min(step, input.size() - start)), output + start);
	}
};

template <class T>
static void Transpose(T* v) // 8 x 8 numbers with 32 bits
{
	std::array<__m256, 8> a;
	std::array<__m256, 8> b;
	std::array<__m256, 8> in;
	std::memcpy(in.data(), v, sizeof(in));
	for (int i = 0; i < 4; ++i)
	{
		a[2 * i] = _mm256_unpacklo_ps(in[2 * i], in[2 * i + 1]);
		a[2 * i + 1] = _mm256_unpackhi_ps(in[2 * i], in[2 * i + 1]);
	}
	for (int i = 0; i < 2; ++i)
	{
		b[4 * i] = _mm256_shuffle_ps(a[4 * i], a[4 * i + 2], 0x44);
		b[4 * i + 1] = _mm256_shuffle_ps(a[4 * i], a[4 * i + 2], 0xee);
		b[4 * i + 2] = _mm256_shuffle_ps(a[4 * i + 1], a[4 * i + 3], 0x44);
		b[4 * i + 3] = _mm256_shuffle_ps(a[4 * i + 1], a[4 * i + 3], 0xee);
	}
	for (int i = 0; i < 4; ++i)
	{
		in[i] = _mm256_permute2f128_ps(b[i], b[i + 4], 0x20);
		in[i + 4] = _mm256_permute2f128_ps(b[i], b[i + 4], 0x31);
	}
	std::memcpy(v, in.data(), sizeof(in));
}

// Cuts each chunk into 8 pieces, one for each lane of a vector. A step of one sample is then a step of one vector, so
// every load is aligned, and none crosses a cache line. The price is turning the numbers around, before and after.
template <int Vectors, size_t Length>
struct Lanes final : Baseline
{
	static constexpr size_t kChunk = 16 * Length; // input samples
	static_assert(Length % 8 == 0 && Length >= kEvenHistory);

	explicit Lanes(size_t) : Baseline(kChunk), lanes(kEvenHistory + Length), results(Length)
	{
		std::memset(lanes.data(), 0, lanes.size() * sizeof(__m256));
	}
	void ProcessChunk(Input input, int16_t* output)
	{
		Split(input);
		const float* const news = &even[kEvenHistory];
		__m256* const now = lanes.data() + kEvenHistory;
		for (size_t t = 0; t < Length; t += 8)
		{
			std::array<__m256, 8> block;
			for (size_t lane = 0; lane < 8; ++lane)
				block[lane] = _mm256_loadu_ps(news + lane * Length + t);
			Transpose(block.data());
			for (size_t j = 0; j < 8; ++j)
				now[t + j] = block[j];
		}
		// What comes before each piece is the end of the one in the lane before
		for (size_t t = 0; t < kEvenHistory; ++t)
		{
			const __m256 rotated = _mm256_permutevar8x32_ps(now[Length - kEvenHistory + t],
				_mm256_setr_epi32(7, 0, 1, 2, 3, 4, 5, 6));
			lanes[t] = _mm256_blend_ps(rotated, _mm256_set1_ps(even[t]), 1);
		}
		size_t t = 0;
		for (; t + Vectors <= Length; t += Vectors)
			Filter<Vectors>(t);
		for (; t < Length; ++t)
			Filter<1>(t);
		for (t = 0; t < Length; t += 8)
		{
			Transpose(&results[t]);
			for (size_t lane = 0; lane < 8; ++lane)
				StoreIq(Float8(results[t + lane]), lane * Length + t, output);
		}
		DropUsed(8 * Length);
	}
	template <int Count>
	__attribute__((always_inline)) void Filter(size_t t)
	{
		const __m256* const middle = &lanes[t + kTaps];
		std::array<__m256, Count> real;
		real.fill(_mm256_setzero_ps());
		for (int k = 0; k < kTaps; ++k)
		{
			const __m256 coefficient = _mm256_broadcast_ss(&coefficients[static_cast<size_t>(k)]);
#pragma GCC unroll 16
			for (int v = 0; v < Count; ++v)
				real[v] = _mm256_fmadd_ps(_mm256_add_ps(middle[v - 1 - k], middle[v + k]), coefficient, real[v]);
		}
#pragma GCC unroll 16
		for (int v = 0; v < Count; ++v)
			results[t + static_cast<size_t>(v)] = real[v];
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += kChunk)
			ProcessChunk(input.subspan(start, kChunk), output + start);
	}

	struct alignas(32) Vector8 { __m256 v; };
	std::vector<__m256, std::allocator<__m256>> lanes;
	std::vector<__m256, std::allocator<__m256>> results;
};

// With 16-bit integers: one instruction multiplies 16 pairs of samples, and adds up two products each. The samples have
// only 12 bits, so the sum of two fits. The coefficients get more bits the smaller they are: their scale is 2^15 for the
// four largest, 2^18 for the next 12 and 2^20 for the rest. Exact: the four largest have 15 more bits.
constexpr int kSumBits = 17; // the scale of the final sum
constexpr int kOutputShift = kSumBits - 3; // 12 bits * 16 / 2

template <int Vectors, bool Exact>
struct IntegerFilter
{
	IntegerFilter()
	{
		const std::vector<float> c = Coefficients();
		const auto scaled = [&](int k, int bits) { return std::lround(std::ldexp(static_cast<double>(c[k]), bits)); };
		const auto pair = [](long a, long b)
		{
			return _mm256_set1_epi32(static_cast<int>((static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(a) & 0xffff)));
		};
		for (int k = 0; k < kTaps; k += 2)
		{
			const int bits = k < 4 ? 15 : k < 16 ? 18 : 20;
			high[k / 2] = pair(scaled(k, bits), scaled(k + 1, bits));
			if (k < 4)
				low[k / 2] = pair(scaled(k, 30) - (scaled(k, 15) << 15), scaled(k + 1, 30) - (scaled(k + 1, 15) << 15));
		}
	}
	// up: each sample and the one after it; down: each sample and the one before it. Step: numbers of 32 bits from one
	// vector of results to the next.
	template <int Step>
	__attribute__((always_inline)) void Filter(const int32_t* up, const int32_t* down, __m256i* results) const
	{
		std::array<__m256i, Vectors> total;
		std::array<__m256i, Vectors> sums;
		const auto load = [](const int32_t* from) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(from)); };
		const auto group = [&](int from, int to, const std::array<__m256i, kTaps / 2>& factors)
		{
			sums.fill(_mm256_setzero_si256());
			for (int p = from; p < to; ++p)
			{
				// In units of samples, which are Step / Vectors-dependent
				constexpr int kUnit = Step; // 32-bit numbers from one result to the next, in one lane
				const __m256i factor = factors[p];
#pragma GCC unroll 16
				for (int v = 0; v < Vectors; ++v)
				{
					const int at = v * 8;
					const __m256i pair = _mm256_add_epi16(load(down - 2 * p * kUnit + at), load(up + 2 * p * kUnit + at));
					sums[v] = _mm256_add_epi32(sums[v], _mm256_madd_epi16(pair, factor));
				}
			}
		};
		group(0, 2, high);
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			total[v] = _mm256_add_epi32(_mm256_slli_epi32(sums[v], kSumBits - 15), _mm256_set1_epi32(1 << (kOutputShift - 1)));
		if constexpr (Exact)
		{
			group(0, 2, low);
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				total[v] = _mm256_add_epi32(total[v], _mm256_srai_epi32(sums[v], 30 - kSumBits));
		}
		group(2, 8, high);
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			total[v] = _mm256_add_epi32(total[v], _mm256_srai_epi32(sums[v], 18 - kSumBits));
		group(8, 28, high);
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
		{
			total[v] = _mm256_add_epi32(total[v], _mm256_srai_epi32(sums[v], 20 - kSumBits));
			results[v] = _mm256_srai_epi32(total[v], kOutputShift);
		}
	}

	std::array<__m256i, kTaps / 2> high;
	std::array<__m256i, kTaps / 2> low;
};

// Keeps I within 16 bits, and puts Q into the upper half. pairs: an even and an odd sample each
static __m256i JoinInteger(__m256i real, __m256i pairs)
{
	const __m256i limited = _mm256_max_epi32(_mm256_min_epi32(real, _mm256_set1_epi32(32767)), _mm256_set1_epi32(-32768));
	return _mm256_blend_epi16(limited, _mm256_slli_epi16(pairs, 3), 0xaa);
}

static __attribute__((always_inline)) inline void Transpose32(const __m256i* in, __m256i* out)
{
	const __m256i a0 = _mm256_unpacklo_epi32(in[0], in[1]), a1 = _mm256_unpackhi_epi32(in[0], in[1]);
	const __m256i a2 = _mm256_unpacklo_epi32(in[2], in[3]), a3 = _mm256_unpackhi_epi32(in[2], in[3]);
	const __m256i a4 = _mm256_unpacklo_epi32(in[4], in[5]), a5 = _mm256_unpackhi_epi32(in[4], in[5]);
	const __m256i a6 = _mm256_unpacklo_epi32(in[6], in[7]), a7 = _mm256_unpackhi_epi32(in[6], in[7]);
	const __m256i b0 = _mm256_unpacklo_epi64(a0, a2), b1 = _mm256_unpackhi_epi64(a0, a2);
	const __m256i b2 = _mm256_unpacklo_epi64(a1, a3), b3 = _mm256_unpackhi_epi64(a1, a3);
	const __m256i b4 = _mm256_unpacklo_epi64(a4, a6), b5 = _mm256_unpackhi_epi64(a4, a6);
	const __m256i b6 = _mm256_unpacklo_epi64(a5, a7), b7 = _mm256_unpackhi_epi64(a5, a7);
	out[0] = _mm256_permute2x128_si256(b0, b4, 0x20);
	out[1] = _mm256_permute2x128_si256(b1, b5, 0x20);
	out[2] = _mm256_permute2x128_si256(b2, b6, 0x20);
	out[3] = _mm256_permute2x128_si256(b3, b7, 0x20);
	out[4] = _mm256_permute2x128_si256(b0, b4, 0x31);
	out[5] = _mm256_permute2x128_si256(b1, b5, 0x31);
	out[6] = _mm256_permute2x128_si256(b2, b6, 0x31);
	out[7] = _mm256_permute2x128_si256(b3, b7, 0x31);
}

// 12-bit samples in pairs, shifted by a quarter of the rate
static __m256i LoadPairs(const int16_t* input)
{
	const __m256i samples = _mm256_srai_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(input)), 4);
	return _mm256_sign_epi16(samples, _mm256_setr_epi16(1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1));
}

template <int Vectors, size_t Chunk, bool Exact>
struct IntegerSideBySide final : Converter
{
	static constexpr size_t kHistory = kEvenHistory + 1;
	static_assert(Chunk % (16 * Vectors) == 0);

	explicit IntegerSideBySide(size_t) : pairs(kHistory + Chunk / 2 + 8), up(kHistory + Chunk / 2 + 8), down(up.Size()) {}

	void ProcessChunk(Input input, int16_t* output)
	{
		const size_t count = input.size() / 2;
		const auto at = [](int32_t* p) { return reinterpret_cast<__m256i*>(p); };
		int32_t* const news = &pairs[kHistory];
		for (size_t i = 0; i < count; i += 8)
			_mm256_storeu_si256(at(news + i), LoadPairs(&input[2 * i]));
		// up[i] needs the sample after i, so it goes one behind
		for (size_t i = 0; i < count; i += 8)
		{
			const __m256i before = _mm256_loadu_si256(at(news + i - 1));
			const __m256i now = _mm256_loadu_si256(at(news + i));
			_mm256_storeu_si256(at(&up[kHistory + i - 1]), _mm256_blend_epi16(before, _mm256_slli_epi32(now, 16), 0xaa));
			_mm256_storeu_si256(at(&down[kHistory + i]), _mm256_blend_epi16(now, _mm256_slli_epi32(before, 16), 0xaa));
		}
		for (size_t i = 0; i < count; i += 8 * Vectors)
		{
			std::array<__m256i, Vectors> real;
			filter.template Filter<1>(&up[kHistory + i - kTaps + 1], &down[kHistory + i - kTaps], real.data());
			for (int v = 0; v < Vectors; ++v)
				_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * i + 16 * v),
					JoinInteger(real[v], _mm256_loadu_si256(at(news + i + 8 * v - kTaps))));
		}
		std::copy_n(&pairs[count], kHistory, &pairs[0]);
		std::copy_n(&up[count], kHistory, &up[0]);
		std::copy_n(&down[count], kHistory, &down[0]);
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += Chunk)
			ProcessChunk(input.subspan(start, std::min(Chunk, input.size() - start)), output + start);
	}

	IntegerFilter<Vectors, Exact> filter;
	base::AlignedBuffer<int32_t> pairs;
	base::AlignedBuffer<int32_t> up;
	base::AlignedBuffer<int32_t> down;
};

template <int Vectors, size_t Length, bool Exact>
struct IntegerLanes final : Converter
{
	static constexpr size_t kChunk = 16 * Length;
	static constexpr size_t kHistory = kEvenHistory + 1;
	static_assert(Length % 8 == 0 && Length % Vectors == 0 && Length >= kHistory);

	explicit IntegerLanes(size_t)
		: pairs(8 * (kHistory + Length)), up(8 * (kHistory + Length)), down(8 * (kHistory + Length)), last(kHistory) {}

	void ProcessChunk(Input input, int16_t* output)
	{
		const auto at = [](int32_t* p) { return reinterpret_cast<__m256i*>(p); };
		__m256i* const p = at(pairs.Data());
		__m256i* const now = p + kHistory;
		for (size_t t = 0; t < Length; t += 8)
		{
			std::array<__m256i, 8> block;
			for (size_t lane = 0; lane < 8; ++lane)
				block[lane] = LoadPairs(&input[2 * (lane * Length + t)]);
			Transpose(block.data());
			for (size_t j = 0; j < 8; ++j)
				now[t + j] = block[j];
		}
		for (size_t t = 0; t < kHistory; ++t)
		{
			const __m256i end = now[Length - kHistory + t];
			const __m256i rotated = _mm256_permutevar8x32_epi32(end, _mm256_setr_epi32(7, 0, 1, 2, 3, 4, 5, 6));
			p[t] = _mm256_blend_epi32(rotated, _mm256_set1_epi32(last[t]), 1);
			last[t] = _mm256_cvtsi256_si32(rotated);
		}
		__m256i* const u = at(up.Data());
		__m256i* const d = at(down.Data());
		for (size_t t = 1; t < kHistory + Length; ++t)
		{
			u[t - 1] = _mm256_blend_epi16(p[t - 1], _mm256_slli_epi32(p[t], 16), 0xaa);
			d[t] = _mm256_blend_epi16(p[t], _mm256_slli_epi32(p[t - 1], 16), 0xaa);
		}
		alignas(32) std::array<__m256i, 8 + Vectors> block;
		size_t filled = 0;
		size_t written = 0;
		for (size_t t = 0; t < Length; t += Vectors)
		{
			filter.template Filter<8>(&up[8 * (kHistory + t - kTaps + 1)], &down[8 * (kHistory + t - kTaps)], &block[filled]);
			for (int v = 0; v < Vectors; ++v)
				block[filled + v] = JoinInteger(block[filled + v], now[static_cast<std::ptrdiff_t>(t) + v - kTaps]);
			filled += Vectors;
			while (filled >= 8)
			{
				Transpose(block.data());
				for (size_t lane = 0; lane < 8; ++lane)
					_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * (lane * Length + written)), block[lane]);
				written += 8;
				filled -= 8;
				std::copy_n(&block[8], filled, &block[0]);
			}
		}
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += kChunk)
			ProcessChunk(input.subspan(start, kChunk), output + start);
	}

	IntegerFilter<Vectors, Exact> filter;
	base::AlignedBuffer<int32_t> pairs; // vectors: for each step in time the samples of 8 pieces
	base::AlignedBuffer<int32_t> up;
	base::AlignedBuffer<int32_t> down;
	std::vector<int32_t> last;
};

// F, second generation. The sums begin with the smallest coefficients, at the finest scale, and are shifted down before
// each group of larger ones, so that every result needs only one register. There are no inner loops, whose ends the CPU
// would guess wrong. LowTaps: how many of the largest coefficients have 15 more bits.
template <int Vectors, size_t Length, int LowTaps>
struct IntegerLanes2 final : Converter
{
	static constexpr size_t kChunk = 16 * Length;
	static constexpr size_t kHistory = kEvenHistory + 1;
	static_assert(Length % 8 == 0 && Length % Vectors == 0 && Length >= kHistory);

	explicit IntegerLanes2(size_t)
		: pairs(8 * (kHistory + Length)), up(8 * (kHistory + Length)), down(8 * (kHistory + Length)), results(8 * Length)
	{
		const std::vector<float> c = Coefficients();
		const auto scaled = [&](int k, int bits) { return std::lround(std::ldexp(static_cast<double>(c[k]), bits)); };
		for (int k = 0; k < kTaps; ++k)
		{
			high[k] = static_cast<int16_t>(scaled(k, k < 4 ? 15 : k < 16 ? 18 : 20));
			if (k < 4)
				low[k] = static_cast<int16_t>(scaled(k, 30) - (scaled(k, 15) << 15));
		}
	}

	template <int From, int To>
	__attribute__((always_inline)) static void Add(const __m256i* u, const __m256i* d, const int16_t* factors, __m256i* sums)
	{
#pragma GCC unroll 64
		for (int k = From; k < To; k += 2)
		{
			int32_t both;
			std::memcpy(&both, factors + k, sizeof(both));
			const __m256i factor = _mm256_set1_epi32(both);
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				sums[v] = _mm256_add_epi32(sums[v], _mm256_madd_epi16(_mm256_add_epi16(d[v - k], u[v + k]), factor));
		}
	}
	template <int Bits>
	__attribute__((always_inline)) static void ShiftDown(__m256i* sums)
	{
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			sums[v] = _mm256_srai_epi32(sums[v], Bits);
	}
	__attribute__((always_inline)) void Filter(const __m256i* u, const __m256i* d, const __m256i* q, __m256i* r) const
	{
		__m256i sums[Vectors];
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			sums[v] = _mm256_setzero_si256();
		if constexpr (LowTaps > 0)
		{
			Add<0, LowTaps>(u, d, low.data(), sums);
			ShiftDown<10>(sums);
		}
		Add<16, kTaps>(u, d, high.data(), sums);
		ShiftDown<2>(sums);
		Add<4, 16>(u, d, high.data(), sums);
		ShiftDown<3>(sums);
		Add<0, 4>(u, d, high.data(), sums);
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			r[v] = JoinInteger(_mm256_srai_epi32(_mm256_add_epi32(sums[v], _mm256_set1_epi32(1 << 11)), 12), q[v]);
	}
	__attribute__((noinline)) void ProcessChunk(const int16_t* input, int16_t* output)
	{
		const auto at = [](int32_t* p) { return reinterpret_cast<__m256i*>(p); };
		__m256i* const p = at(pairs.Data());
		__m256i* const u = at(up.Data());
		__m256i* const d = at(down.Data());
		__m256i* const now = p + kHistory;
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length + t));
			Transpose32(block, now + t);
		}
		const __m256i order = _mm256_setr_epi32(7, 0, 1, 2, 3, 4, 5, 6);
		for (size_t t = 0; t < kHistory; ++t)
		{
			// The lowest lane goes on where the highest one of the chunk before has ended
			const __m256i rotated = _mm256_permutevar8x32_epi32(now[Length - kHistory + t], order);
			p[t] = _mm256_blend_epi32(rotated, last[t], 1);
			last[t] = rotated;
		}
		__m256i before = p[0];
		for (size_t t = 1; t < kHistory + Length; ++t)
		{
			const __m256i sample = p[t];
			_mm256_store_si256(u + t - 1, _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa));
			_mm256_store_si256(d + t, _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa));
			before = sample;
		}
		__m256i* const r = at(results.Data());
		for (size_t t = 0; t < Length; t += Vectors)
			Filter(u + kHistory + t - kTaps + 1, d + kHistory + t - kTaps, now + t - kTaps, r + t);
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
			Transpose32(r + t, block);
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * (lane * Length + t)), block[lane]);
		}
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += kChunk)
			ProcessChunk(&input[start], output + start);
	}

	alignas(4) std::array<int16_t, kTaps> high = {};
	alignas(4) std::array<int16_t, 4> low = {};
	base::AlignedBuffer<int32_t> pairs;
	base::AlignedBuffer<int32_t> up;
	base::AlignedBuffer<int32_t> down;
	base::AlignedBuffer<int32_t> results;
	alignas(32) __m256i last[kHistory] = {};
};

// F, third generation: F2 with compact loops, which fit into the cache for decoded instructions. All arrays are in one
// piece of memory, placed so that the results never have the same lowest 12 bits in their addresses as the samples
// that are read next: the CPU takes that for the same place, and waits.
template <int Vectors, size_t Length, bool Placed = true>
struct IntegerLanes3 final : Converter
{
	static constexpr size_t kChunk = 16 * Length;
	static constexpr size_t kHistory = kEvenHistory + 1;
	static constexpr size_t kPage = 128; // vectors in 4096 bytes
	static constexpr size_t kStride = Placed ? (kHistory + Length + kPage - 1) / kPage * kPage : kHistory + Length;
	static_assert(Length % 8 == 0 && Length % Vectors == 0 && Length >= kHistory);

	explicit IntegerLanes3(size_t) : memory(8 * (5 * kStride + kPage + 2 * kHistory))
	{
		const std::vector<float> c = Coefficients();
		const auto scaled = [&](int k, int bits) { return std::lround(std::ldexp(static_cast<double>(c[k]), bits)); };
		for (int k = 0; k < kTaps; ++k)
		{
			high[k] = static_cast<int16_t>(scaled(k, k < 4 ? 15 : k < 16 ? 18 : 20));
			if (k < 4)
				low[k] = static_cast<int16_t>(scaled(k, 30) - (scaled(k, 15) << 15));
		}
		u = reinterpret_cast<__m256i*>(memory.Data());
		d = u + kStride;
		p = d + kStride;
		r = p + kStride + (Placed ? kHistory + 2 * Vectors + 1 : 0) % kPage;
	}
	template <int From, int To>
	__attribute__((always_inline)) static void Add(const __m256i* up, const __m256i* down, const int16_t* factors, __m256i* sums)
	{
		const __m256i* a = down - From;
		const __m256i* b = up + From;
#pragma GCC unroll 1
		for (int k = From; k < To; k += 2, a -= 2, b += 2)
		{
			int32_t both;
			std::memcpy(&both, factors + k, sizeof(both));
			const __m256i factor = _mm256_set1_epi32(both);
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				sums[v] = _mm256_add_epi32(sums[v], _mm256_madd_epi16(_mm256_add_epi16(a[v], b[v]), factor));
		}
	}
	template <int Bits>
	__attribute__((always_inline)) static void ShiftDown(__m256i* sums)
	{
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			sums[v] = _mm256_srai_epi32(sums[v], Bits);
	}
	__attribute__((noinline)) void ProcessChunk(const int16_t* input, int16_t* output)
	{
		__m256i* const now = p + kHistory;
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length + t));
			Transpose32(block, now + t);
		}
		const __m256i order = _mm256_setr_epi32(7, 0, 1, 2, 3, 4, 5, 6);
		for (size_t t = 0; t < kHistory; ++t)
		{
			const __m256i rotated = _mm256_permutevar8x32_epi32(now[Length - kHistory + t], order);
			p[t] = _mm256_blend_epi32(rotated, last[t], 1);
			last[t] = rotated;
		}
		__m256i before = p[0];
		for (size_t t = 1; t < kHistory + Length; ++t)
		{
			const __m256i sample = p[t];
			u[t - 1] = _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa);
			d[t] = _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa);
			before = sample;
		}
		for (size_t t = 0; t < Length; t += Vectors)
		{
			const __m256i* const up = u + kHistory + t - kTaps + 1;
			const __m256i* const down = d + kHistory + t - kTaps;
			__m256i sums[Vectors];
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				sums[v] = _mm256_setzero_si256();
			Add<0, 4>(up, down, low.data(), sums);
			ShiftDown<10>(sums);
			Add<16, kTaps>(up, down, high.data(), sums);
			ShiftDown<2>(sums);
			Add<4, 16>(up, down, high.data(), sums);
			ShiftDown<3>(sums);
			Add<0, 4>(up, down, high.data(), sums);
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				r[t + v] = _mm256_srai_epi32(_mm256_add_epi32(sums[v], _mm256_set1_epi32(1 << 11)), 12);
		}
		const __m256i* const q = now - kTaps;
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
				block[j] = JoinInteger(r[t + j], q[t + j]);
			Transpose32(block, block);
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * (lane * Length + t)), block[lane]);
		}
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += kChunk)
			ProcessChunk(&input[start], output + start);
	}

	alignas(4) std::array<int16_t, kTaps> high = {};
	alignas(4) std::array<int16_t, 4> low = {};
	base::AlignedBuffer<int32_t> memory;
	__m256i* u;
	__m256i* d;
	__m256i* p;
	__m256i* r;
	alignas(32) __m256i last[kHistory] = {};
};

// F, fourth generation: one loop does everything for 8 steps in time, so that only the filter's window is in use, and
// nothing is stored just to be read by the next pass.
template <int Vectors, size_t Length, int LowTaps = 4, size_t Offset = 32>
struct IntegerLanes4 final : Converter
{
	static constexpr size_t kChunk = 16 * Length;
	static constexpr size_t kHistory = kEvenHistory + 1;
	static constexpr size_t kPage = 128; // vectors in 4096 bytes
	static constexpr size_t kStride = (kHistory + Length + kPage - 1) / kPage * kPage + Offset;
	static_assert(Length % 8 == 0 && 8 % Vectors == 0 && Length >= kHistory);

	explicit IntegerLanes4(size_t) : memory(8 * 3 * kStride)
	{
		const std::vector<float> c = Coefficients();
		const auto scaled = [&](int k, int bits) { return std::lround(std::ldexp(static_cast<double>(c[k]), bits)); };
		for (int k = 0; k < kTaps; ++k)
		{
			high[k] = static_cast<int16_t>(scaled(k, k < 4 ? 15 : k < 16 ? 18 : 20));
			if (k < 4)
				low[k] = static_cast<int16_t>(scaled(k, 30) - (scaled(k, 15) << 15));
		}
	}
	template <int From, int To>
	__attribute__((always_inline)) static void Add(const __m256i* up, const __m256i* down, const int16_t* factors, __m256i* sums)
	{
		const __m256i* a = down - From;
		const __m256i* b = up + From;
#pragma GCC unroll 1
		for (int k = From; k < To; k += 2, a -= 2, b += 2)
		{
			int32_t both;
			std::memcpy(&both, factors + k, sizeof(both));
			const __m256i factor = _mm256_set1_epi32(both);
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				sums[v] = _mm256_add_epi32(sums[v], _mm256_madd_epi16(_mm256_add_epi16(a[v], b[v]), factor));
		}
	}
	template <int Bits>
	__attribute__((always_inline)) static void ShiftDown(__m256i* sums)
	{
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			sums[v] = _mm256_srai_epi32(sums[v], Bits);
	}
	__attribute__((always_inline)) static void Filter(const __m256i* up, const __m256i* down, const int16_t* high,
		const int16_t* low, __m256i* r)
	{
		__m256i sums[Vectors];
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			sums[v] = _mm256_setzero_si256();
		if constexpr (LowTaps > 0)
		{
			Add<0, LowTaps>(up, down, low, sums);
			ShiftDown<10>(sums);
		}
		Add<16, kTaps>(up, down, high, sums);
		ShiftDown<2>(sums);
		Add<4, 16>(up, down, high, sums);
		ShiftDown<3>(sums);
		Add<0, 4>(up, down, high, sums);
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			r[v] = _mm256_srai_epi32(_mm256_add_epi32(sums[v], _mm256_set1_epi32(1 << 11)), 12);
	}
	__attribute__((noinline)) void ProcessChunk(const int16_t* input, int16_t* output)
	{
		__m256i* const u = reinterpret_cast<__m256i*>(memory.Data()) + kHistory;
		__m256i* const d = u + kStride;
		__m256i* const q = d + kStride + Offset; // only the odd samples count
		const __m256i order = _mm256_setr_epi32(7, 0, 1, 2, 3, 4, 5, 6);
		const int16_t* const h = high.data();
		const int16_t* const l = low.data();
		__m256i before = beforeAll;
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length + t));
			Transpose32(block, block);
			if (t == 0)
			{
				// The sample before the first one of each lane is the last one of the lane before. That is only known
				// after the whole chunk, so it is read from the input.
				alignas(32) int32_t ends[8];
				ends[0] = lastPair;
				for (size_t lane = 1; lane < 8; ++lane)
					ends[lane] = Pair(input + 2 * lane * Length - 2, true);
				before = _mm256_load_si256(reinterpret_cast<const __m256i*>(ends));
			}
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
			{
				const __m256i sample = block[j];
				u[t + j - 1] = _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa);
				d[t + j] = _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa);
				q[t + j] = sample;
				before = sample;
			}
			__m256i r[8];
#pragma GCC unroll 8
			for (int v = 0; v < 8; v += Vectors)
				Filter(u + t + v - kTaps + 1, d + t + v - kTaps, h, l, r + v);
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
				r[j] = JoinInteger(r[j], q[t + j - kTaps]);
			Transpose32(r, r);
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * (lane * Length + t)), r[lane]);
		}
		(void)order;
		lastPair = Pair(input + kChunk - 2, true);
	}
	static int32_t Pair(const int16_t* samples, bool isOdd)
	{
		const int sign = isOdd ? -1 : 1;
		const auto low = static_cast<uint16_t>(sign * (samples[0] >> 4));
		const auto high = static_cast<uint16_t>(sign * (samples[1] >> 4));
		return static_cast<int32_t>(low | (static_cast<uint32_t>(high) << 16));
	}
	// What comes before each lane: from the input itself, as far as it is there
	__attribute__((noinline)) void PrepareHistory(const int16_t* input)
	{
		__m256i* const u = reinterpret_cast<__m256i*>(memory.Data()) + kHistory;
		__m256i* const d = u + kStride;
		__m256i* const q = d + kStride + Offset;
		__m256i before = _mm256_setzero_si256();
		for (size_t t = 0; t < kHistory; t += 8)
		{
			__m256i block[8];
			block[0] = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(&history[t]));
#pragma GCC unroll 8
			for (size_t lane = 1; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length - kHistory + t));
			Transpose32(block, block);
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
			{
				const std::ptrdiff_t at = static_cast<std::ptrdiff_t>(t + j) - static_cast<std::ptrdiff_t>(kHistory);
				const __m256i sample = block[j];
				if (t + j > 0)
					u[at - 1] = _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa);
				d[at] = _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa);
				q[at] = sample;
				before = sample;
			}
		}
		beforeAll = before;
		for (size_t t = 0; t < kHistory; t += 8)
			_mm256_storeu_si256(reinterpret_cast<__m256i*>(&history[t]), LoadPairs(input + kChunk - 2 * kHistory + 2 * t));
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += kChunk)
		{
			PrepareHistory(&input[start]);
			ProcessChunk(&input[start], output + start);
		}
	}

	alignas(4) std::array<int16_t, kTaps> high = {};
	alignas(4) std::array<int16_t, 4> low = {};
	base::AlignedBuffer<int32_t> memory;
	std::array<int32_t, kHistory> history = {}; // the samples before the lowest lane
	int32_t lastPair = 0;
	alignas(32) __m256i beforeAll = {};
};

// F, fifth generation: F4, but the compiler can neither unroll the loops nor carry values over to the next
// iteration, for which it has too few registers. One loop does everything for 8 steps in time, so that only the filter's window is in use, and
// nothing is stored just to be read by the next pass.
template <int Vectors, size_t Length, size_t Offset = 32>
struct IntegerLanes5 final : Converter
{
	static constexpr size_t kChunk = 16 * Length;
	static constexpr size_t kHistory = kEvenHistory + 1;
	static constexpr size_t kPage = 128; // vectors in 4096 bytes
	static constexpr size_t kStride = (kHistory + Length + kPage - 1) / kPage * kPage + Offset;
	static_assert(Length % 8 == 0 && 8 % Vectors == 0 && Length >= kHistory);

	explicit IntegerLanes5(size_t) : memory(8 * 3 * kStride)
	{
		const std::vector<float> c = Coefficients();
		const auto scaled = [&](int k, int bits) { return std::lround(std::ldexp(static_cast<double>(c[k]), bits)); };
		int filled = 0;
		const auto add = [&](int k, int bits, int coarseBits)
		{
			const auto part = [&](int i) { return static_cast<uint32_t>(scaled(i, bits) - (coarseBits ? scaled(i, coarseBits) << (bits - coarseBits) : 0)) & 0xffff; };
			factors[static_cast<size_t>(filled++)] = static_cast<int32_t>(part(k) | (part(k + 1) << 16));
		};
		for (int k = 0; k < 4; k += 2)
			add(k, 30, 15);
		for (int k = 16; k < kTaps; k += 2)
			add(k, 20, 0);
		for (int k = 4; k < 16; k += 2)
			add(k, 18, 0);
		for (int k = 0; k < 4; k += 2)
			add(k, 15, 0);
	}
	// From the finest scale to the coarsest. After each group, the sum is shifted down to the scale of the next.
	struct Group
	{
		int pairs;
		int shift;
		std::ptrdiff_t first; // the first coefficient
	};
	__attribute__((always_inline)) static void Filter(const __m256i* up, const __m256i* down, const int32_t* factors,
		const std::array<Group, 4>& groups, __m256i* r)
	{
		__m256i sums[Vectors];
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			sums[v] = _mm256_setzero_si256();
		for (const Group& group : groups)
		{
			const __m256i* a = down - group.first;
			const __m256i* b = up + group.first;
			const int32_t* const end = factors + group.pairs;
			do
			{
				const __m256i factor = _mm256_set1_epi32(*factors);
#pragma GCC unroll 16
				for (int v = 0; v < Vectors; ++v)
					sums[v] = _mm256_add_epi32(sums[v], _mm256_madd_epi16(_mm256_add_epi16(a[v], b[v]), factor));
				a -= 2;
				b += 2;
			} while (++factors != end);
			const __m128i shift = _mm_cvtsi32_si128(group.shift);
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				sums[v] = _mm256_sra_epi32(sums[v], shift);
		}
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			r[v] = _mm256_srai_epi32(_mm256_add_epi32(sums[v], _mm256_set1_epi32(1 << 11)), 12);
	}
	__attribute__((noinline)) void ProcessChunk(const int16_t* input, int16_t* output)
	{
		__m256i* const u = reinterpret_cast<__m256i*>(memory.Data()) + kHistory;
		__m256i* const d = u + kStride;
		__m256i* const q = d + kStride + Offset; // only the odd samples count
		__m256i before = beforeAll;
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length + t));
			Transpose32(block, block);
			if (t == 0)
			{
				// The sample before the first one of each lane is the last one of the lane before. That is only known
				// after the whole chunk, so it is read from the input.
				alignas(32) int32_t ends[8];
				ends[0] = lastPair;
				for (size_t lane = 1; lane < 8; ++lane)
					ends[lane] = Pair(input + 2 * lane * Length - 2, true);
				before = _mm256_load_si256(reinterpret_cast<const __m256i*>(ends));
			}
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
			{
				const __m256i sample = block[j];
				u[t + j - 1] = _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa);
				d[t + j] = _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa);
				q[t + j] = sample;
				before = sample;
			}
			__m256i r[8];
#pragma GCC unroll 8
			for (int v = 0; v < 8; v += Vectors)
				Filter(u + t + v - kTaps + 1, d + t + v - kTaps, factors.data(), groups, r + v);
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
				r[j] = JoinInteger(r[j], q[t + j - kTaps]);
			Transpose32(r, r);
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * (lane * Length + t)), r[lane]);
		}
		lastPair = Pair(input + kChunk - 2, true);
	}
	static int32_t Pair(const int16_t* samples, bool isOdd)
	{
		const int sign = isOdd ? -1 : 1;
		const auto low = static_cast<uint16_t>(sign * (samples[0] >> 4));
		const auto high = static_cast<uint16_t>(sign * (samples[1] >> 4));
		return static_cast<int32_t>(low | (static_cast<uint32_t>(high) << 16));
	}
	// What comes before each lane: from the input itself, as far as it is there
	__attribute__((noinline)) void PrepareHistory(const int16_t* input)
	{
		__m256i* const u = reinterpret_cast<__m256i*>(memory.Data()) + kHistory;
		__m256i* const d = u + kStride;
		__m256i* const q = d + kStride + Offset;
		__m256i before = _mm256_setzero_si256();
		for (size_t t = 0; t < kHistory; t += 8)
		{
			__m256i block[8];
			block[0] = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(&history[t]));
#pragma GCC unroll 8
			for (size_t lane = 1; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length - kHistory + t));
			Transpose32(block, block);
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
			{
				const std::ptrdiff_t at = static_cast<std::ptrdiff_t>(t + j) - static_cast<std::ptrdiff_t>(kHistory);
				const __m256i sample = block[j];
				if (t + j > 0)
					u[at - 1] = _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa);
				d[at] = _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa);
				q[at] = sample;
				before = sample;
			}
		}
		beforeAll = before;
		for (size_t t = 0; t < kHistory; t += 8)
			_mm256_storeu_si256(reinterpret_cast<__m256i*>(&history[t]), LoadPairs(input + kChunk - 2 * kHistory + 2 * t));
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += kChunk)
		{
			PrepareHistory(&input[start]);
			ProcessChunk(&input[start], output + start);
		}
	}

	std::array<int32_t, 30> factors = {}; // two coefficients each
	std::array<Group, 4> groups = {{{2, 10, 0}, {20, 2, 16}, {6, 3, 4}, {2, 0, 0}}};
	base::AlignedBuffer<int32_t> memory;
	std::array<int32_t, kHistory> history = {}; // the samples before the lowest lane
	int32_t lastPair = 0;
	alignas(32) __m256i beforeAll = {};
};

// F, sixth generation: F5 with two factors, so four coefficients, in each pass of the inner loop
template <int Vectors, size_t Length, size_t Offset = 32>
struct IntegerLanes6 final : Converter
{
	static constexpr size_t kChunk = 16 * Length;
	static constexpr size_t kHistory = kEvenHistory + 1;
	static constexpr size_t kPage = 128; // vectors in 4096 bytes
	static constexpr size_t kStride = (kHistory + Length + kPage - 1) / kPage * kPage + Offset;
	static_assert(Length % 8 == 0 && 8 % Vectors == 0 && Length >= kHistory);

	explicit IntegerLanes6(size_t) : memory(8 * 3 * kStride)
	{
		const std::vector<float> c = Coefficients();
		const auto scaled = [&](int k, int bits) { return std::lround(std::ldexp(static_cast<double>(c[k]), bits)); };
		int filled = 0;
		const auto add = [&](int k, int bits, int coarseBits)
		{
			const auto part = [&](int i) { return static_cast<uint32_t>(scaled(i, bits) - (coarseBits ? scaled(i, coarseBits) << (bits - coarseBits) : 0)) & 0xffff; };
			factors[static_cast<size_t>(filled++)] = static_cast<int32_t>(part(k) | (part(k + 1) << 16));
		};
		for (int k = 0; k < 4; k += 2)
			add(k, 30, 15);
		for (int k = 16; k < kTaps; k += 2)
			add(k, 20, 0);
		for (int k = 4; k < 16; k += 2)
			add(k, 18, 0);
		for (int k = 0; k < 4; k += 2)
			add(k, 15, 0);
	}
	// From the finest scale to the coarsest. After each group, the sum is shifted down to the scale of the next.
	struct Group
	{
		int pairs;
		int shift;
		std::ptrdiff_t first; // the first coefficient
	};
	__attribute__((always_inline)) static void Filter(const __m256i* up, const __m256i* down, const int32_t* factors,
		const std::array<Group, 4>& groups, __m256i* r)
	{
		__m256i sums[Vectors];
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			sums[v] = _mm256_setzero_si256();
		for (const Group& group : groups)
		{
			const __m256i* a = down - group.first;
			const __m256i* b = up + group.first;
			const int32_t* const end = factors + group.pairs;
			do
			{
				const __m256i first = _mm256_set1_epi32(factors[0]);
				const __m256i second = _mm256_set1_epi32(factors[1]);
#pragma GCC unroll 16
				for (int v = 0; v < Vectors; ++v)
				{
					const __m256i one = _mm256_madd_epi16(_mm256_add_epi16(a[v], b[v]), first);
					const __m256i two = _mm256_madd_epi16(_mm256_add_epi16(a[v - 2], b[v + 2]), second);
					sums[v] = _mm256_add_epi32(sums[v], _mm256_add_epi32(one, two));
				}
				a -= 4;
				b += 4;
				factors += 2;
			} while (factors != end);
			const __m128i shift = _mm_cvtsi32_si128(group.shift);
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				sums[v] = _mm256_sra_epi32(sums[v], shift);
		}
#pragma GCC unroll 16
		for (int v = 0; v < Vectors; ++v)
			r[v] = _mm256_srai_epi32(_mm256_add_epi32(sums[v], _mm256_set1_epi32(1 << 11)), 12);
	}
	__attribute__((noinline)) void ProcessChunk(const int16_t* input, int16_t* output)
	{
		__m256i* const u = reinterpret_cast<__m256i*>(memory.Data()) + kHistory;
		__m256i* const d = u + kStride;
		__m256i* const q = d + kStride + Offset; // only the odd samples count
		__m256i before = beforeAll;
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length + t));
			Transpose32(block, block);
			if (t == 0)
			{
				// The sample before the first one of each lane is the last one of the lane before. That is only known
				// after the whole chunk, so it is read from the input.
				alignas(32) int32_t ends[8];
				ends[0] = lastPair;
				for (size_t lane = 1; lane < 8; ++lane)
					ends[lane] = Pair(input + 2 * lane * Length - 2, true);
				before = _mm256_load_si256(reinterpret_cast<const __m256i*>(ends));
			}
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
			{
				const __m256i sample = block[j];
				u[t + j - 1] = _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa);
				d[t + j] = _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa);
				q[t + j] = sample;
				before = sample;
			}
			__m256i r[8];
#pragma GCC unroll 8
			for (int v = 0; v < 8; v += Vectors)
				Filter(u + t + v - kTaps + 1, d + t + v - kTaps, factors.data(), groups, r + v);
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
				r[j] = JoinInteger(r[j], q[t + j - kTaps]);
			Transpose32(r, r);
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * (lane * Length + t)), r[lane]);
		}
		lastPair = Pair(input + kChunk - 2, true);
	}
	static int32_t Pair(const int16_t* samples, bool isOdd)
	{
		const int sign = isOdd ? -1 : 1;
		const auto low = static_cast<uint16_t>(sign * (samples[0] >> 4));
		const auto high = static_cast<uint16_t>(sign * (samples[1] >> 4));
		return static_cast<int32_t>(low | (static_cast<uint32_t>(high) << 16));
	}
	// What comes before each lane: from the input itself, as far as it is there
	__attribute__((noinline)) void PrepareHistory(const int16_t* input)
	{
		__m256i* const u = reinterpret_cast<__m256i*>(memory.Data()) + kHistory;
		__m256i* const d = u + kStride;
		__m256i* const q = d + kStride + Offset;
		__m256i before = _mm256_setzero_si256();
		for (size_t t = 0; t < kHistory; t += 8)
		{
			__m256i block[8];
			block[0] = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(&history[t]));
#pragma GCC unroll 8
			for (size_t lane = 1; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length - kHistory + t));
			Transpose32(block, block);
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
			{
				const std::ptrdiff_t at = static_cast<std::ptrdiff_t>(t + j) - static_cast<std::ptrdiff_t>(kHistory);
				const __m256i sample = block[j];
				if (t + j > 0)
					u[at - 1] = _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa);
				d[at] = _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa);
				q[at] = sample;
				before = sample;
			}
		}
		beforeAll = before;
		for (size_t t = 0; t < kHistory; t += 8)
			_mm256_storeu_si256(reinterpret_cast<__m256i*>(&history[t]), LoadPairs(input + kChunk - 2 * kHistory + 2 * t));
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += kChunk)
		{
			PrepareHistory(&input[start]);
			ProcessChunk(&input[start], output + start);
		}
	}

	std::array<int32_t, 30> factors = {}; // two coefficients each
	std::array<Group, 4> groups = {{{2, 10, 0}, {20, 2, 16}, {6, 3, 4}, {2, 0, 0}}};
	base::AlignedBuffer<int32_t> memory;
	std::array<int32_t, kHistory> history = {}; // the samples before the lowest lane
	int32_t lastPair = 0;
	alignas(32) __m256i beforeAll = {};
};

// D, second generation: without inner loops, and the samples stay integers until they are in their lanes
template <int Vectors, size_t Length>
struct Lanes2 final : Converter
{
	static constexpr size_t kChunk = 16 * Length;
	static constexpr size_t kHistory = kEvenHistory;
	static_assert(Length % 8 == 0 && Length % Vectors == 0 && Length >= kHistory);

	explicit Lanes2(size_t) : even(8 * (kHistory + Length)), pairs(8 * (kTaps + Length)), results(8 * Length), c(Coefficients())
	{
		for (float& value : c)
			value *= 8; // 12 bits to 16, and half
	}
	__attribute__((noinline)) void ProcessChunk(const int16_t* input, int16_t* output)
	{
		__m256* const e = reinterpret_cast<__m256*>(even.Data());
		__m256i* const p = reinterpret_cast<__m256i*>(pairs.Data());
		__m256* const nowEven = e + kHistory;
		__m256i* const now = p + kTaps;
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				block[lane] = LoadPairs(input + 2 * (lane * Length + t));
			Transpose32(block, now + t);
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
				nowEven[t + j] = _mm256_cvtepi32_ps(_mm256_srai_epi32(_mm256_slli_epi32(now[t + j], 16), 16));
		}
		const __m256i order = _mm256_setr_epi32(7, 0, 1, 2, 3, 4, 5, 6);
		for (size_t t = 0; t < kHistory; ++t)
		{
			const __m256 rotated = _mm256_permutevar8x32_ps(nowEven[Length - kHistory + t], order);
			e[t] = _mm256_blend_ps(rotated, lastEven[t], 1);
			lastEven[t] = rotated;
		}
		for (size_t t = 0; t < kTaps; ++t)
		{
			const __m256i rotated = _mm256_permutevar8x32_epi32(now[Length - kTaps + t], order);
			p[t] = _mm256_blend_epi32(rotated, last[t], 1);
			last[t] = rotated;
		}
		__m256i* const r = reinterpret_cast<__m256i*>(results.Data());
		for (size_t t = 0; t < Length; t += Vectors)
		{
			const __m256* const middle = e + t + kTaps;
			__m256 sums[Vectors];
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				sums[v] = _mm256_setzero_ps();
#pragma GCC unroll 64
			for (int k = 0; k < kTaps; ++k)
			{
				const __m256 factor = _mm256_broadcast_ss(&c[static_cast<size_t>(k)]);
#pragma GCC unroll 16
				for (int v = 0; v < Vectors; ++v)
					sums[v] = _mm256_fmadd_ps(_mm256_add_ps(middle[v - 1 - k], middle[v + k]), factor, sums[v]);
			}
#pragma GCC unroll 16
			for (int v = 0; v < Vectors; ++v)
				r[t + v] = JoinInteger(_mm256_cvtps_epi32(sums[v]), p[t + v]);
		}
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
			Transpose32(r + t, block);
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * (lane * Length + t)), block[lane]);
		}
	}
	void Process(Input input, int16_t* output) override
	{
		for (size_t start = 0; start < input.size(); start += kChunk)
			ProcessChunk(&input[start], output + start);
	}

	base::AlignedBuffer<float> even;
	base::AlignedBuffer<int32_t> pairs;
	base::AlignedBuffer<int32_t> results;
	std::vector<float> c;
	alignas(32) __m256 lastEven[kHistory] = {};
	alignas(32) __m256i last[kTaps] = {};
};

// Filters by multiplying spectra, with FFTW: two pieces at once, as the real and the imaginary part
template <int Size>
struct FourierFilter final : Baseline
{
	static constexpr size_t kStep = (Size - kEvenHistory) / 8 * 8;

	explicit FourierFilter(size_t maxInput) : Baseline(maxInput + 4 * Size)
	{
		work = fftwf_alloc_complex(Size);
		response = fftwf_alloc_complex(Size);
		forward = fftwf_plan_dft_1d(Size, work, work, FFTW_FORWARD, FFTW_PATIENT);
		backward = fftwf_plan_dft_1d(Size, work, work, FFTW_BACKWARD, FFTW_PATIENT);
		std::memset(work, 0, sizeof(fftwf_complex) * Size);
		for (int k = 0; k < kTaps; ++k)
			work[kTaps - 1 - k][0] = work[kTaps + k][0] = coefficients[k] / Size;
		fftwf_execute(forward);
		std::memcpy(response, work, sizeof(fftwf_complex) * Size);
	}
	void Process(Input input, int16_t* output) override
	{
		Split(input);
		const size_t count = input.size() / 2;
		for (size_t start = 0; start < count; start += 2 * kStep)
		{
			for (size_t i = 0; i < Size; i += 8)
			{
				const auto [a, b] = base::JoinRealImaginary(Float8::Load(&even[start + i]), Float8::Load(&even[start + kStep + i]));
				a.Store(&work[i][0]);
				b.Store(&work[i + 4][0]);
			}
			fftwf_execute(forward);
			for (size_t i = 0; i < Size; i += 4)
				ComplexMultiply(Float8::Load(&work[i][0]), Float8::Load(&response[i][0])).Store(&work[i][0]);
			fftwf_execute(backward);
			for (size_t i = 0; i < kStep; i += 8)
			{
				const auto [a, b] = base::SplitRealImaginary(Float8::Load(&work[kEvenHistory + i][0]),
					Float8::Load(&work[kEvenHistory + i + 4][0]));
				if (start + i < count)
					StoreIq(a, start + i, output);
				if (start + kStep + i < count)
					StoreIq(b, start + kStep + i, output);
			}
		}
		DropUsed(count);
	}

	fftwf_complex* work;
	fftwf_complex* response;
	fftwf_plan forward;
	fftwf_plan backward;
};

struct Project final : Converter // what is in src/ now
{
	explicit Project(size_t maxInput) : converter(static_cast<int>(maxInput)) {}
	void Process(Input input, int16_t* output) override { converter.Process(input, output); }
	dsp::RealToIqConverter converter;
};

// Compares with the same filter in double precision, before rounding
static void Check(const char* name, Converter& converter, Converter& baseline, double deviation)
{
	constexpr size_t kCount = 3 * harness::kTransferSamples;
	std::vector<int16_t> input(kCount);
	std::mt19937 random(5);
	std::normal_distribution<double> noise(0, deviation);
	for (int16_t& sample : input)
		sample = static_cast<int16_t>(16 * std::clamp(std::lround(noise(random) / 16), -2048L, 2047L));
	std::vector<int16_t> output(kCount);
	std::vector<int16_t> expected(kCount);
	for (size_t start = 0; start < kCount; start += harness::kTransferSamples)
	{
		converter.Process(Input(input).subspan(start, harness::kTransferSamples), &output[start]);
		baseline.Process(Input(input).subspan(start, harness::kTransferSamples), &expected[start]);
	}
	const std::vector<float> c = Coefficients();
	double highest = 0;
	double power = 0;
	size_t different = 0;
	int largest = 0;
	size_t checked = 0;
	for (size_t i = 0; i < kCount / 2; ++i)
	{
		const int difference = std::max(std::abs(output[2 * i] - expected[2 * i]), std::abs(output[2 * i + 1] - expected[2 * i + 1]));
		largest = std::max(largest, difference);
		different += difference != 0;
		if (i < 200 || i % 7 != 0)
			continue;
		double exact = 0;
		const auto value = [&](size_t j) { return (j % 2 ? -0.5 : 0.5) * input[2 * j]; };
		for (size_t k = 0; k < kTaps; ++k)
			exact += c[k] * (value(i - kTaps - k) + value(i - kTaps + 1 + k));
		if (std::abs(exact) > 32766)
			continue;
		const double error = output[2 * i] - exact;
		highest = std::max(highest, std::abs(error));
		power += error * error;
		++checked;
	}
	std::printf("%-44s %9.0f %10zu of %zu %8d %12.4f %10.4f\n", name, deviation, different, kCount / 2, largest, highest,
		std::sqrt(power / static_cast<double>(checked)));
}

int main(int argc, char** argv)
{
	const int rounds = argc > 1 ? std::atoi(argv[1]) : 40;
	const std::string wanted = argc > 2 ? argv[2] : ""; // only variants whose names contain it, and the baseline
	const size_t size = harness::kTransferSamples;
	std::vector<std::pair<std::string, std::function<std::unique_ptr<Converter>()>>> makers;
	const auto add = [&]<class T>(const char* name) 
	{
		if (makers.empty() || std::string(name).contains(wanted))
			makers.push_back({name, [size] { return std::make_unique<T>(size); }});
	};
	add.operator()<Baseline>("A  baseline");
	add.operator()<Project>("   src/ as it is now");
	add.operator()<SideBySide<2, 0>>("B2 float, 2 vectors side by side");
	add.operator()<SideBySide<4, 0>>("B4 float, 4 vectors side by side");
	add.operator()<SideBySide<6, 0>>("B6 float, 6 vectors side by side");
	add.operator()<SideBySide<8, 0>>("B8 float, 8 vectors side by side");
	add.operator()<SideBySide<12, 0>>("B12 float, 12 vectors side by side");
	add.operator()<SideBySide<8, 2048>>("C  B8 in chunks of 2048 samples");
	add.operator()<SideBySide<8, 4096>>("C  B8 in chunks of 4096 samples");
	add.operator()<SideBySide<8, 8192>>("C  B8 in chunks of 8192 samples");
	add.operator()<SideBySide<8, 16384>>("C  B8 in chunks of 16384 samples");
	add.operator()<SideBySide<12, 8192>>("C  B12 in chunks of 8192 samples");
	add.operator()<Lanes<8, 128>>("D1 float, 8 lanes of 128, 8 vectors");
	add.operator()<Lanes<8, 256>>("D1 float, 8 lanes of 256, 8 vectors");
	add.operator()<Lanes<12, 384>>("D1 float, 8 lanes of 384, 12 vectors");
	add.operator()<IntegerSideBySide<4, 4096, false>>("E  int16, 4 vectors, chunks of 4096");
	add.operator()<IntegerSideBySide<8, 4096, false>>("E  int16, 8 vectors, chunks of 4096");
	add.operator()<IntegerSideBySide<8, 4096, true>>("E  int16 exact, 8 vectors, chunks of 4096");
	add.operator()<IntegerLanes<4, 128, false>>("F1 int16, 8 lanes of 128, 4 vectors");
	add.operator()<IntegerLanes<8, 128, false>>("F1 int16, 8 lanes of 128, 8 vectors");
	add.operator()<IntegerLanes<8, 256, false>>("F1 int16, 8 lanes of 256, 8 vectors");
	add.operator()<IntegerLanes<8, 128, true>>("F1 int16 exact, 8 lanes of 128, 8 vectors");
	add.operator()<IntegerLanes<8, 256, true>>("F1 int16 exact, 8 lanes of 256, 8 vectors");
	add.operator()<Lanes2<8, 128>>("D2 float, 8 lanes of 128, 8 vectors");
	add.operator()<Lanes2<8, 256>>("D2 float, 8 lanes of 256, 8 vectors");
	add.operator()<Lanes2<12, 192>>("D2 float, 8 lanes of 192, 12 vectors");
	add.operator()<IntegerLanes2<4, 128, 4>>("F2 int16, 8 lanes of 128, 4 vectors");
	add.operator()<IntegerLanes2<8, 128, 4>>("F2 int16, 8 lanes of 128, 8 vectors");
	add.operator()<IntegerLanes2<8, 128, 0>>("F2 int16 less exact, 128, 8 vectors");
	add.operator()<IntegerLanes2<8, 192, 4>>("F2 int16, 8 lanes of 192, 8 vectors");
	add.operator()<IntegerLanes2<8, 256, 4>>("F2 int16, 8 lanes of 256, 8 vectors");
	add.operator()<IntegerLanes2<8, 384, 4>>("F2 int16, 8 lanes of 384, 8 vectors");
	add.operator()<IntegerLanes2<12, 192, 4>>("F2 int16, 8 lanes of 192, 12 vectors");
	add.operator()<IntegerLanes3<4, 128, false>>("F3 int16, 128, 4 vectors, not placed");
	add.operator()<IntegerLanes3<4, 128>>("F3 int16, 8 lanes of 128, 4 vectors");
	add.operator()<IntegerLanes3<4, 192>>("F3 int16, 8 lanes of 192, 4 vectors");
	add.operator()<IntegerLanes3<4, 256>>("F3 int16, 8 lanes of 256, 4 vectors");
	add.operator()<IntegerLanes3<6, 192>>("F3 int16, 8 lanes of 192, 6 vectors");
	add.operator()<IntegerLanes3<8, 128, false>>("F3 int16, 128, 8 vectors, not placed");
	add.operator()<IntegerLanes3<8, 128>>("F3 int16, 8 lanes of 128, 8 vectors");
	add.operator()<IntegerLanes3<8, 192>>("F3 int16, 8 lanes of 192, 8 vectors");
	add.operator()<IntegerLanes3<8, 256>>("F3 int16, 8 lanes of 256, 8 vectors");
	add.operator()<IntegerLanes3<8, 384>>("F3 int16, 8 lanes of 384, 8 vectors");
	add.operator()<IntegerLanes4<4, 128>>("F4 int16, 8 lanes of 128, 4 vectors");
	add.operator()<IntegerLanes4<4, 256>>("F4 int16, 8 lanes of 256, 4 vectors");
	add.operator()<IntegerLanes4<4, 384>>("F4 int16, 8 lanes of 384, 4 vectors");
	add.operator()<IntegerLanes4<8, 128>>("F4 int16, 8 lanes of 128, 8 vectors");
	add.operator()<IntegerLanes4<8, 256>>("F4 int16, 8 lanes of 256, 8 vectors");
	add.operator()<IntegerLanes4<8, 256, 4, 0>>("F4 int16, 256, 8 vectors, not placed");
	add.operator()<IntegerLanes4<8, 256, 0>>("F4 int16 less exact, 256, 8 vectors");
	add.operator()<IntegerLanes4<8, 384>>("F4 int16, 8 lanes of 384, 8 vectors");
	add.operator()<IntegerLanes4<8, 768>>("F4 int16, 8 lanes of 768, 8 vectors");
	add.operator()<IntegerLanes5<4, 128>>("F5 int16, 8 lanes of 128, 4 vectors");
	add.operator()<IntegerLanes5<4, 256>>("F5 int16, 8 lanes of 256, 4 vectors");
	add.operator()<IntegerLanes5<8, 128>>("F5 int16, 8 lanes of 128, 8 vectors");
	add.operator()<IntegerLanes5<8, 256>>("F5 int16, 8 lanes of 256, 8 vectors");
	add.operator()<IntegerLanes5<8, 256, 0>>("F5 int16, 256, 8 vectors, not placed");
	add.operator()<IntegerLanes5<8, 384>>("F5 int16, 8 lanes of 384, 8 vectors");
	add.operator()<IntegerLanes5<8, 768>>("F5 int16, 8 lanes of 768, 8 vectors");
	add.operator()<IntegerLanes6<2, 384>>("F6 int16, 8 lanes of 384, 2 vectors");
	add.operator()<IntegerLanes6<4, 128>>("F6 int16, 8 lanes of 128, 4 vectors");
	add.operator()<IntegerLanes6<4, 256>>("F6 int16, 8 lanes of 256, 4 vectors");
	add.operator()<IntegerLanes6<4, 384>>("F6 int16, 8 lanes of 384, 4 vectors");
	add.operator()<IntegerLanes6<4, 768>>("F6 int16, 8 lanes of 768, 4 vectors");
	add.operator()<IntegerLanes6<8, 384>>("F6 int16, 8 lanes of 384, 8 vectors");
	add.operator()<IntegerLanes6<8, 768>>("F6 int16, 8 lanes of 768, 8 vectors");
	add.operator()<FourierFilter<1024>>("G  FFTW, 1024 points");
	add.operator()<FourierFilter<2048>>("G  FFTW, 2048 points");

	std::printf("%-44s %9s %20s %8s %12s %10s\n", "output", "deviation", "other than A", "at most", "exact: most", "rms");
	for (const double deviation : {300.0, 3000.0, 30000.0})
	{
		for (const auto& [name, make] : makers)
			Check(name.c_str(), *make(), *makers[0].second(), deviation);
	}

	std::vector<base::AlignedBuffer<int16_t>> inputs;
	std::vector<base::AlignedBuffer<int16_t>> outputs;
	std::minstd_rand random;
	for (int i = 0; i < harness::kBuffers; ++i)
	{
		inputs.emplace_back(size);
		outputs.emplace_back(size);
		for (int16_t& sample : inputs.back().Span())
			sample = static_cast<int16_t>(16 * (static_cast<int>(random() % 512) - 256));
	}
	std::vector<std::unique_ptr<Converter>> converters;
	std::vector<harness::Variant> variants;
	for (const auto& [name, make] : makers)
	{
		converters.push_back(make());
		variants.push_back({name, [&, converter = converters.back().get()](int i)
			{ converter->Process(inputs[static_cast<size_t>(i)].Span(), outputs[static_cast<size_t>(i)].Data()); }});
	}
	harness::Compare(variants, rounds);
}
