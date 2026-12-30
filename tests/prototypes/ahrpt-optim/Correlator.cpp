// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Variants of the correlation with the three markers, over a whole window

#include "Harness.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "bitstream/CcsdsFrameDecoder.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "dsp/MarkerCorrelator.hpp"

#include <array>
#include <cmath>
#include <complex>
#include <random>
#include <vector>

using base::Float8;
using Complex = std::complex<float>;

// The values of a function at eight positions, from 0 on. table: its values at whole numbers, one more than the highest
// position. Between them, it is taken as a line.
static Float8 LookUpBetween(const float* table, Float8 positions)
{
	const __m256i indices = _mm256_cvttps_epi32(positions.Value());
	const Float8 before(_mm256_i32gather_ps(table, indices, sizeof(float)));
	const Float8 after(_mm256_i32gather_ps(table + 1, indices, sizeof(float)));
	return MultiplyAdd(after - before, positions - Float8(_mm256_cvtepi32_ps(indices)), before);
}

constexpr size_t kSamples = 349'525;
constexpr size_t kPatterns = 3;
constexpr size_t kPiece = 1024;
constexpr float kLevel = 128; // of the integers: a sample of 1
constexpr float kMost = 7; // of a part of a sample

struct Term
{
	size_t offset; // samples
	int quarter; // turns: it counts times i^quarter
};

struct Pattern
{
	std::vector<Term> whole; // symbols with both parts
	std::vector<std::pair<size_t, Complex>> half; // and those with one
	size_t samples;
	float scale;
};
std::vector<Pattern> patterns;
std::vector<dsp::MarkerCorrelator::Pattern> plain;

base::AlignedBuffer<Complex> samples;
base::AlignedBuffer<float> scores, expected;
base::AlignedBuffer<int16_t> integers;

void MakePatterns()
{
	constexpr std::array<bitstream::ConvolutionalCode::Places, 3> kPlaces = {{{0, 1}, {-1, 3}, {2, -1}}};
	const bitstream::ConvolutionalCode code(0171, 0133, kPlaces);
	std::array<uint8_t, 4> first, second;
	code.Encode(bitstream::CcsdsFrameDecoder::kMarker, 0, first, second);
	for (size_t shift = 0; shift < 3; ++shift)
	{
		dsp::MarkerCorrelator::Pattern symbols((shift + 32 + 2) / 3 * 2);
		for (size_t bit = 6; bit < 32; ++bit)
		{
			const auto add = [&](const std::array<uint8_t, 4>& coded, int place)
			{
				if (place < 0)
					return;
				const size_t sent = (shift + bit) / 3 * 4 + static_cast<size_t>(place);
				const float sign = (coded[bit / 8] >> (7 - bit % 8) & 1) != 0 ? -1.0f : 1.0f;
				symbols[sent / 2] += sent % 2 == 0 ? Complex(sign, 0) : Complex(0, sign);
			};
			add(first, kPlaces[(shift + bit) % 3].first);
			add(second, kPlaces[(shift + bit) % 3].second);
		}
		plain.push_back(symbols);
		Pattern pattern{};
		float power = 0;
		for (size_t i = 0; i < symbols.size(); ++i)
		{
			const Complex p = symbols[i];
			power += std::norm(p);
			if (p == Complex())
				continue;
			pattern.samples = 2 * i + 1;
			if (p.real() == 0 || p.imag() == 0)
			{
				pattern.half.push_back({2 * i, std::conj(p) * Complex(1, 1)}); // +-1 +-i
				continue;
			}
			// conj(p) * (1 + i) / 2 is a multiple of a quarter turn
			const Complex turned = std::conj(p) * Complex(0.5f, 0.5f);
			const int quarter = turned.real() > 0.5f ? 0 : turned.imag() > 0.5f ? 1 : turned.real() < -0.5f ? 2 : 3;
			pattern.whole.push_back({2 * i, quarter});
		}
		pattern.scale = 1 / std::sqrt(power) / std::sqrt(8.0f) ; // the sums are 2 * (1 + i) times as large
		pattern.scale = 1 / std::sqrt(power) / std::sqrt(2.0f);
		patterns.push_back(pattern);
	}
}

// ln I0(7 c) - 12.25, exact to 0.002, from c^2
template <bool kIsFast>
inline Float8 Likelihood(Float8 powers)
{
	Float8 c, t;
	if constexpr (kIsFast)
	{
		const Float8 least = Max(powers, Float8(1e-6f));
		const __m256 y = _mm256_rsqrt_ps(least.Value());
		// One step of Newton's method for each
		const Float8 half = least * Float8(y) * Float8(0.5f);
		c = Float8(_mm256_fnmadd_ps((half * Float8(y)).Value(), (least * Float8(y)).Value(), (Float8(1.5f) * least * Float8(y)).Value()));
		const Float8 bottom = c + Float8(1);
		const __m256 r = _mm256_rcp_ps(bottom.Value());
		t = Float8(r) * Float8(_mm256_fnmadd_ps(bottom.Value(), r, _mm256_set1_ps(2)));
	}
	else
	{
		c = Sqrt(powers);
		t = Float8(1) / (c + Float8(1));
	}
	Float8 sum(-47.3947f);
	for (const float next : {161.87233f, -214.82307f, 145.55165f, -54.365225f, 13.031101f, -16.12737f})
		sum = MultiplyAdd(sum, t, Float8(next));
	return MultiplyAdd(c, Float8(7), sum);
}

// One addition for each symbol instead of two multiplications
void Floats(size_t number, const Float8 toPowers, float* result)
{
	const Pattern& pattern = patterns[number];
	const size_t places = kSamples - pattern.samples + 1;
	for (size_t n = 0; n + 16 <= places; n += 16)
	{
		std::array<Float8, 4> u, v; // times 1 and times i
		for (const Term& term : pattern.whole)
		{
			const Complex* const source = &samples[n + term.offset];
			std::array<Float8, 4>& sums = term.quarter % 2 == 0 ? u : v;
			if (term.quarter < 2)
				for (size_t k = 0; k < 4; ++k)
					sums[k] = sums[k] + Float8::Load(source + 4 * k);
			else
				for (size_t k = 0; k < 4; ++k)
					sums[k] = sums[k] - Float8::Load(source + 4 * k);
		}
		for (const auto& [offset, factor] : pattern.half)
			for (size_t k = 0; k < 4; ++k)
			{
				const Float8 values = Float8::Load(&samples[n + offset + 4 * k]);
				u[k] = MultiplyAdd(values, Float8(factor.real() / 2), u[k]);
				v[k] = MultiplyAdd(values, Float8(factor.imag() / 2), v[k]);
			}
		for (size_t k = 0; k < 4; k += 2)
			Likelihood<true>(ComplexPowers(AddTimesI(u[k], v[k]), AddTimesI(u[k + 1], v[k + 1])) * toPowers * Float8(4)).Store(result + n + 4 * k);
	}
}

// Real and imaginary parts of the integers in turns

void ToIntegers(size_t first, size_t count)
{
	const Float8 level(kLevel), most(kMost * kLevel);
	for (size_t i = first; i < first + count; i += 4)
	{
		const Float8 x = Float8::Load(&samples[i]) * level;
		Max(Min(x, most), Float8() - most).Store(&integers[2 * i]);
	}
}

inline __m256i LoadInts(const int16_t* source) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(source)); }
inline __m256i SwapPairs(__m256i value)
{
	return _mm256_shuffle_epi8(value, _mm256_setr_epi8(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13, 2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13));
}
const __m256i kConjugate = _mm256_set1_epi32(0x0001ffff); // -1 for the real part

inline Float8 PowerOf(__m256i u, __m256i v)
{
	// u + i v
	const __m256i sum = _mm256_add_epi16(u, _mm256_sign_epi16(SwapPairs(v), kConjugate));
	return Float8(_mm256_cvtepi32_ps(_mm256_madd_epi16(sum, sum)));
}

// All doubled, as the symbols with only one part count half
template <bool kIsFast>
void Integers(size_t number, float* result)
{
	const Pattern& pattern = patterns[number];
	const size_t places = kSamples - pattern.samples + 1;
	const Float8 toPowers(pattern.scale * pattern.scale / (kLevel * kLevel));
	for (size_t n = 0; n + 16 <= places; n += 16)
	{
		std::array<std::array<__m256i, 2>, 2> sums{};
		for (const Term& term : pattern.whole)
		{
			const int16_t* const source = &integers[2 * (n + term.offset)];
			std::array<__m256i, 2>& own = sums[static_cast<size_t>(term.quarter % 2)];
			if (term.quarter < 2)
			{
				own[0] = _mm256_add_epi16(own[0], LoadInts(source));
				own[1] = _mm256_add_epi16(own[1], LoadInts(source + 16));
			}
			else
			{
				own[0] = _mm256_sub_epi16(own[0], LoadInts(source));
				own[1] = _mm256_sub_epi16(own[1], LoadInts(source + 16));
			}
		}
		for (size_t k = 0; k < 2; ++k)
		{
			__m256i u = _mm256_slli_epi16(sums[0][k], 1), v = _mm256_slli_epi16(sums[1][k], 1);
			for (const auto& [offset, factor] : pattern.half)
			{
				const __m256i x = LoadInts(&integers[2 * (n + offset) + 16 * k]);
				u = _mm256_add_epi16(u, _mm256_sign_epi16(x, _mm256_set1_epi16(factor.real() > 0 ? 1 : -1)));
				v = _mm256_add_epi16(v, _mm256_sign_epi16(x, _mm256_set1_epi16(factor.imag() > 0 ? 1 : -1)));
			}
			Likelihood<kIsFast>(PowerOf(u, v) * toPowers).Store(result + n + 8 * k);
		}
	}
}

// Sums of two neighbouring symbols, the second one turned by a multiple of a quarter turn: x[n] + i^q x[n + 2]
struct Pairs
{
	alignas(64) std::array<std::array<int16_t, 2 * (kPiece + 64)>, 4> sums;
};
Pairs pairs;

struct PairTerm
{
	size_t pairs; // which sums
	size_t offset;
	bool isTurned;
	bool isNegative;
};
std::array<std::vector<PairTerm>, kPatterns> pairTerms;
std::array<std::vector<Term>, kPatterns> singles;

void MakePairs()
{
	for (size_t number = 0; number < kPatterns; ++number)
	{
		const std::vector<Term>& whole = patterns[number].whole;
		for (size_t i = 0; i < whole.size();)
		{
			if (i + 1 < whole.size() && whole[i + 1].offset == whole[i].offset + 2)
			{
				const int turn = (whole[i + 1].quarter - whole[i].quarter + 4) % 4;
				pairTerms[number].push_back({static_cast<size_t>(turn), whole[i].offset, whole[i].quarter % 2 != 0, whole[i].quarter >= 2});
				i += 2;
			}
			else
				singles[number].push_back(whole[i++]);
		}
	}
}

template <size_t kVectors>
void PairedPiece(size_t number, size_t n, size_t count, float* result)
{
	const Pattern& pattern = patterns[number];
	const Float8 toPowers(pattern.scale * pattern.scale / (kLevel * kLevel));
	for (size_t i = 0; i < count; i += 8 * kVectors)
	{
		std::array<std::array<__m256i, kVectors>, 2> sums{};
		const auto add = [&](const int16_t* source, bool isTurned, bool isNegative)
		{
			std::array<__m256i, kVectors>& own = sums[isTurned ? 1 : 0];
			if (isNegative)
				for (size_t k = 0; k < kVectors; ++k)
					own[k] = _mm256_sub_epi16(own[k], LoadInts(source + 16 * k));
			else
				for (size_t k = 0; k < kVectors; ++k)
					own[k] = _mm256_add_epi16(own[k], LoadInts(source + 16 * k));
		};
		for (const PairTerm& term : pairTerms[number])
			add(&pairs.sums[term.pairs][2 * (i + term.offset)], term.isTurned, term.isNegative);
		for (const Term& term : singles[number])
			add(&integers[2 * (n + i + term.offset)], term.quarter % 2 != 0, term.quarter >= 2);
		for (size_t k = 0; k < kVectors; ++k)
		{
			__m256i u = _mm256_slli_epi16(sums[0][k], 1), v = _mm256_slli_epi16(sums[1][k], 1);
			for (const auto& [offset, factor] : pattern.half)
			{
				const __m256i x = LoadInts(&integers[2 * (n + i + offset) + 16 * k]);
				u = _mm256_add_epi16(u, _mm256_sign_epi16(x, _mm256_set1_epi16(factor.real() > 0 ? 1 : -1)));
				v = _mm256_add_epi16(v, _mm256_sign_epi16(x, _mm256_set1_epi16(factor.imag() > 0 ? 1 : -1)));
			}
			Likelihood<true>(PowerOf(u, v) * toPowers).Store(result + i + 8 * k);
		}
	}
}

// The same loop with everything that depends on the pattern known when compiling isn't possible in general, but the
// signs can go into the data: all of the four turns are there for each sample
template <size_t kVectors>
void Paired()
{
	for (size_t n = 0; n + kPiece + 64 <= kSamples; n += kPiece)
	{
		ToIntegers(n == 0 ? 0 : n + 64, n == 0 ? kPiece + 64 : kPiece);
		for (size_t i = 0; i < kPiece + 40; i += 8)
		{
			const __m256i a = LoadInts(&integers[2 * (n + i)]), b = LoadInts(&integers[2 * (n + i) + 4]);
			const __m256i turned = _mm256_sign_epi16(SwapPairs(b), kConjugate);
			_mm256_store_si256(reinterpret_cast<__m256i*>(&pairs.sums[0][2 * i]), _mm256_add_epi16(a, b));
			_mm256_store_si256(reinterpret_cast<__m256i*>(&pairs.sums[1][2 * i]), _mm256_add_epi16(a, turned));
			_mm256_store_si256(reinterpret_cast<__m256i*>(&pairs.sums[2][2 * i]), _mm256_sub_epi16(a, b));
			_mm256_store_si256(reinterpret_cast<__m256i*>(&pairs.sums[3][2 * i]), _mm256_sub_epi16(a, turned));
		}
		for (size_t number = 0; number < kPatterns; ++number)
			PairedPiece<kVectors>(number, n, kPiece, &scores[number * kSamples + n]);
	}
}

// The terms sorted by what is done with them, so that every sum stays in its register
const int16_t* halfSource;
struct Sorted
{
	std::array<std::vector<const int16_t*>, 4> lists; // by quarter turns. Pointers for the first place of a piece.
};
std::array<Sorted, kPatterns> sorted;

// The likelihood from a table, for any level of the marker
base::AlignedBuffer<float> table;
float tableSteps;
void MakeTable(float stepsPerUnit)
{
	tableSteps = stepsPerUnit;
	table.Reset(static_cast<size_t>(16 * stepsPerUnit) + 2);
	for (size_t i = 0; i < table.Size(); ++i)
		table[i] = static_cast<float>(std::log(std::cyl_bessel_i(0.0, 7.0 * static_cast<double>(i) / stepsPerUnit)) - 12.25);
}
enum class Way { Polynomial, RootAndTable, ApproximateRootAndTable };
template <Way kWay>
Float8 Finish(Float8 powers)
{
	if constexpr (kWay == Way::Polynomial)
		return Likelihood<true>(powers);
	Float8 root;
	if constexpr (kWay == Way::RootAndTable)
		root = Sqrt(powers);
	else
	{
		const Float8 least = Max(powers, Float8(1e-6f));
		const __m256 y = _mm256_rsqrt_ps(least.Value());
		const Float8 rough = least * Float8(y);
		root = Float8(_mm256_fnmadd_ps((rough * Float8(y)).Value(), (rough * Float8(0.5f)).Value(), (rough * Float8(1.5f)).Value()));
	}
	return LookUpBetween(table.Data(), Min(root * Float8(tableSteps), Float8(16 * tableSteps)));
}

template <size_t kVectors, bool kHasHalf, Way kWay>
void SortedPiece(size_t number, float* result)
{
	const Pattern& pattern = patterns[number];
	const Float8 toPowers(pattern.scale * pattern.scale / (kLevel * kLevel));
	const __m256i realSign = _mm256_set1_epi16(kHasHalf && pattern.half[0].second.real() < 0 ? -1 : 1);
	const __m256i imaginarySign = _mm256_set1_epi16(kHasHalf && pattern.half[0].second.imag() < 0 ? -1 : 1);
	for (size_t i = 0; i < kPiece; i += 8 * kVectors)
	{
		[&]<size_t... k>(std::index_sequence<k...>)
		{
			const auto addUp = [&](const std::vector<const int16_t*>& plus, const std::vector<const int16_t*>& minus)
			{
				std::array<__m256i, kVectors> own{};
				for (const int16_t* const source : plus)
					((own[k] = _mm256_add_epi16(own[k], LoadInts(source + 2 * i + 16 * k))), ...);
				for (const int16_t* const source : minus)
					((own[k] = _mm256_sub_epi16(own[k], LoadInts(source + 2 * i + 16 * k))), ...);
				return own;
			};
			const std::array<__m256i, kVectors> u = addUp(sorted[number].lists[0], sorted[number].lists[2]);
			const std::array<__m256i, kVectors> v = addUp(sorted[number].lists[1], sorted[number].lists[3]);
			const auto finish = [&](size_t vector)
			{
				__m256i a = _mm256_slli_epi16(u[vector], 1), b = _mm256_slli_epi16(v[vector], 1);
				if constexpr (kHasHalf)
				{
					const __m256i x = LoadInts(halfSource + 2 * i + 16 * vector);
					a = _mm256_add_epi16(a, _mm256_sign_epi16(x, realSign));
					b = _mm256_add_epi16(b, _mm256_sign_epi16(x, imaginarySign));
				}
				Finish<kWay>(PowerOf(a, b) * toPowers).Store(result + i + 8 * vector);
			};
			(finish(k), ...);
		}(std::make_index_sequence<kVectors>());
	}
}

template <size_t kVectors, Way kWay = Way::Polynomial>
void SortedPairs()
{
	for (size_t n = 0; n + kPiece + 64 <= kSamples; n += kPiece)
	{
		// Only this piece, at the same place each time
		const Float8 level(kLevel), most(kMost * kLevel);
		for (size_t i = 0; i < kPiece + 48; i += 4)
			Max(Min(Float8::Load(&samples[n + i]) * level, most), Float8() - most).Store(&integers[2 * i]);
		for (size_t i = 0; i < kPiece + 40; i += 8)
		{
			const __m256i a = LoadInts(&integers[2 * i]), b = LoadInts(&integers[2 * i + 4]);
			const __m256i turned = _mm256_sign_epi16(SwapPairs(b), kConjugate);
			_mm256_store_si256(reinterpret_cast<__m256i*>(&pairs.sums[0][2 * i]), _mm256_add_epi16(a, b));
			_mm256_store_si256(reinterpret_cast<__m256i*>(&pairs.sums[1][2 * i]), _mm256_add_epi16(a, turned));
			_mm256_store_si256(reinterpret_cast<__m256i*>(&pairs.sums[2][2 * i]), _mm256_sub_epi16(a, b));
			_mm256_store_si256(reinterpret_cast<__m256i*>(&pairs.sums[3][2 * i]), _mm256_sub_epi16(a, turned));
		}
		for (size_t number = 0; number < kPatterns; ++number)
		{
			if (patterns[number].half.empty())
				SortedPiece<kVectors, false, kWay>(number, &scores[number * kSamples + n]);
			else
			{
				halfSource = &integers[2 * patterns[number].half[0].first];
				SortedPiece<kVectors, true, kWay>(number, &scores[number * kSamples + n]);
			}
		}
	}
}

void SortTerms()
{
	for (size_t number = 0; number < kPatterns; ++number)
	{
		for (const PairTerm& term : pairTerms[number])
			sorted[number].lists[(term.isTurned ? 1u : 0u) + (term.isNegative ? 2u : 0u)].push_back(&pairs.sums[term.pairs][2 * term.offset]);
		for (const Term& term : singles[number])
			sorted[number].lists[static_cast<size_t>(term.quarter)].push_back(&integers[2 * term.offset]);
		std::printf("pattern %zu: %zu pairs, %zu single symbols, %zu with one part\n", number, pairTerms[number].size(), singles[number].size(), patterns[number].half.size());
	}
}

int main(int argc, char**)
{
	MakePatterns();
	MakePairs();
	samples.Reset(kSamples + 64);
	integers.Reset(2 * (kSamples + 64));
	SortTerms();
	scores.Reset(3 * kSamples);
	expected.Reset(3 * kSamples);
	std::minstd_rand random;
	std::normal_distribution<float> noise(0, std::sqrt(0.5f));
	for (Complex& sample : samples.Span().first(kSamples))
		sample = {noise(random), noise(random)};
	// A clear marker of each kind
	for (size_t number = 0; number < 3; ++number)
		for (size_t i = 0; i < plain[number].size(); ++i)
			samples[1000 * (number + 1) + 2 * i] += plain[number][i];
	const dsp::MarkerCorrelator now(plain, 3.5f);
	const auto runNow = [&](float* result)
	{
		for (size_t i = 0; i < 3; ++i)
			now.Score(samples.Span().first(kSamples), i, {result + i * kSamples, kSamples});
	};
	const auto floats = [] { for (size_t i = 0; i < 3; ++i) Floats(i, Float8(patterns[i].scale * patterns[i].scale), &scores[i * kSamples]); };
	const auto integersOnly = []<bool kIsFast>(std::bool_constant<kIsFast>)
	{
		for (size_t n = 0; n < kSamples; n += 4096)
			ToIntegers(n, std::min<size_t>(4096, kSamples - n));
		for (size_t i = 0; i < 3; ++i)
			Integers<kIsFast>(i, &scores[i * kSamples]);
	};
	MakeTable(argc > 1 ? 256 : 32);
	runNow(expected.Data());
	const auto check = [&](const char* name, auto&& run)
	{
		scores.Clear();
		run();
		float worst = 0;
		for (size_t i = 0; i < 3; ++i)
			for (size_t n = 0; n < kSamples - 2048; ++n)
				worst = std::max(worst, std::abs(scores[i * kSamples + n] - expected[i * kSamples + n]));
		std::printf("%-20s differs by %.4f at most; the markers have %.2f, %.2f, %.2f instead of %.2f, %.2f, %.2f\n", name, worst, scores[1000], scores[kSamples + 2000],
			scores[2 * kSamples + 3000], expected[1000], expected[kSamples + 2000], expected[2 * kSamples + 3000]);
	};
	check("floats", floats);
	check("integers", [&] { integersOnly(std::true_type()); });
	check("pairs", Paired<2>);
	check("sorted", SortedPairs<2>);
	std::puts("");
	harness::Compare("three markers, for each sample", {
		{"now", [&] { runNow(scores.Data()); }},
		{"floats, an addition for each symbol", floats},
		{"16-bit integers, root and division", [&] { integersOnly(std::false_type()); }},
		{"16-bit integers, both approximated", [&] { integersOnly(std::true_type()); }},
		{"shared sums of pairs, 1 vector", Paired<1>},
		{"2 vectors", Paired<2>},
		{"4 vectors", Paired<4>},
		{"sorted by turn, 1 vector", SortedPairs<1>},
		{"2 vectors", SortedPairs<2>},
		{"4 vectors", SortedPairs<4>},
		{"4 vectors, root and table", SortedPairs<4, Way::RootAndTable>},
		{"4 vectors, approximate root and table", SortedPairs<4, Way::ApproximateRootAndTable>},
	}, kSamples, 20);
}
