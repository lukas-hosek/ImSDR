// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Variants of the Viterbi decoder's two halves, for frames of 8192 bits at 4 to 5 dB: the way there and the way back

#include "Harness.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "bitstream/ViterbiDecoder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

constexpr size_t kBits = 8192;
constexpr size_t kFrames = 24;
constexpr std::array<bitstream::ConvolutionalCode::Places, 3> kPlaces = {{{0, 1}, {-1, 3}, {2, -1}}};
constexpr size_t kButterflies = 32;

struct Frame
{
	std::vector<int16_t> first, second;
	std::vector<uint8_t> bits;
};
std::vector<Frame> frames;
alignas(64) std::array<int16_t, kButterflies> firstSigns, secondSigns;
alignas(64) std::array<int8_t, kButterflies> branchPlaces, firstSigns8, secondSigns8;
alignas(64) std::array<int16_t, 64> metrics;
base::AlignedBuffer<uint64_t> decisions(kBits + 8);
size_t redone = 0;
base::AlignedBuffer<uint8_t> found(kBits / 8 + 8);

void MakeSigns(uint8_t generator, std::array<int16_t, kButterflies>& signs)
{
	for (size_t state = 0; state < kButterflies; ++state)
	{
		size_t ones = 0;
		for (int age = 1; age <= 6; ++age)
			ones += state >> (age - 1) & generator >> (6 - age) & 1;
		signs[state] = ones % 2 == 0 ? 1 : -1;
	}
}

inline __m256i Load(const void* source) { return _mm256_load_si256(static_cast<const __m256i*>(source)); }

// The way there

template <bool kIsShuffled>
void There(const Frame& frame)
{
	__m256i m[4];
	for (size_t i = 0; i < 4; ++i)
		m[i] = _mm256_setzero_si256();
	const __m256i s1[2] = {Load(&firstSigns[0]), Load(&firstSigns[16])}, s2[2] = {Load(&secondSigns[0]), Load(&secondSigns[16])};
	alignas(32) std::array<std::array<uint8_t, 32>, 2> shuffles;
	for (size_t i = 0; i < 32; ++i)
	{
		// The branch metric is one of a + b, a - b, -a + b, -a - b
		const uint8_t kind = static_cast<uint8_t>((firstSigns[i] < 0 ? 2 : 0) + (secondSigns[i] < 0 ? 1 : 0));
		shuffles[i / 16][2 * (i % 16)] = 2 * kind;
		shuffles[i / 16][2 * (i % 16) + 1] = 2 * kind + 1;
	}
	const __m256i places[2] = {Load(&shuffles[0]), Load(&shuffles[1])};
	for (size_t t = 0; t < kBits; ++t)
	{
		__m256i branches[2];
		if constexpr (kIsShuffled)
		{
			const int a = frame.first[t], b = frame.second[t];
			const uint32_t low = static_cast<uint16_t>(a + b) | static_cast<uint32_t>(a - b) << 16;
			const uint32_t high = static_cast<uint16_t>(b - a) | static_cast<uint32_t>(-a - b) << 16;
			const __m256i all = _mm256_set1_epi64x(static_cast<int64_t>(low | static_cast<uint64_t>(high) << 32));
			for (size_t i = 0; i < 2; ++i)
				branches[i] = _mm256_shuffle_epi8(all, places[i]);
		}
		else
		{
			const __m256i a = _mm256_set1_epi16(frame.first[t]), b = _mm256_set1_epi16(frame.second[t]);
			for (size_t i = 0; i < 2; ++i)
				branches[i] = _mm256_add_epi16(_mm256_sign_epi16(a, s1[i]), _mm256_sign_epi16(b, s2[i]));
		}
		__m256i n[4];
		uint64_t chosen = 0;
#pragma GCC unroll 2
		for (size_t i = 0; i < 2; ++i)
		{
			const __m256i a = _mm256_adds_epi16(m[i], branches[i]), b = _mm256_subs_epi16(m[i + 2], branches[i]);
			const __m256i c = _mm256_subs_epi16(m[i], branches[i]), d = _mm256_adds_epi16(m[i + 2], branches[i]);
			const __m256i to0 = _mm256_max_epi16(a, b), to1 = _mm256_max_epi16(c, d);
			const __m256i bytes = _mm256_permute4x64_epi64(_mm256_packs_epi16(_mm256_cmpgt_epi16(b, a), _mm256_cmpgt_epi16(d, c)), 0b11011000);
			chosen |= static_cast<uint64_t>(static_cast<uint32_t>(_mm256_movemask_epi8(bytes))) << (32 * i);
			const __m256i outer = _mm256_unpacklo_epi16(to0, to1), inner = _mm256_unpackhi_epi16(to0, to1);
			n[2 * i] = _mm256_permute2x128_si256(outer, inner, 0x20);
			n[2 * i + 1] = _mm256_permute2x128_si256(outer, inner, 0x31);
		}
		decisions[t] = chosen;
		for (size_t i = 0; i < 4; ++i)
			m[i] = n[i];
		if (t % 32 == 31)
		{
			// Any state's metric will do for bringing them back, as none is far from the others
			const __m256i best = _mm256_broadcastw_epi16(_mm256_castsi256_si128(m[0]));
			for (size_t i = 0; i < 4; ++i)
				m[i] = _mm256_subs_epi16(m[i], best);
		}
	}
	for (size_t i = 0; i < 4; ++i)
		_mm256_store_si256(reinterpret_cast<__m256i*>(&metrics[16 * i]), m[i]);
}

// 8 bits for each metric: all 64 states in two vectors. The soft bits lose 5 of their 10 bits.
template <int kShift, int kMost8 = 10>
void There8(const Frame& frame)
{
	__m256i m0 = _mm256_setzero_si256(), m1 = m0;
	const __m256i s1 = Load(&firstSigns8), s2 = Load(&secondSigns8);
	alignas(32) static std::array<int8_t, kBits> first8, second8;
	const auto reduce = [](const std::vector<int16_t>& soft, std::array<int8_t, kBits>& reduced)
	{
		const __m256i most = _mm256_set1_epi8(kMost8), half = _mm256_set1_epi16(1 << (kShift - 1));
		for (size_t i = 0; i < kBits; i += 32)
		{
			const auto get = [&](size_t at) { return _mm256_srai_epi16(_mm256_add_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(&soft[at])), half), kShift); };
			const __m256i bytes = _mm256_permute4x64_epi64(_mm256_packs_epi16(get(i), get(i + 16)), 0b11011000);
			_mm256_store_si256(reinterpret_cast<__m256i*>(&reduced[i]), _mm256_max_epi8(_mm256_min_epi8(bytes, most), _mm256_sub_epi8(_mm256_setzero_si256(), most)));
		}
	};
	reduce(frame.first, first8);
	reduce(frame.second, second8);
	for (size_t t = 0; t < kBits; ++t)
	{
		const __m256i branch = _mm256_add_epi8(_mm256_sign_epi8(_mm256_set1_epi8(first8[t]), s1),
			_mm256_sign_epi8(_mm256_set1_epi8(second8[t]), s2));
		const __m256i a = _mm256_adds_epi8(m0, branch), b = _mm256_subs_epi8(m1, branch);
		const __m256i c = _mm256_subs_epi8(m0, branch), d = _mm256_adds_epi8(m1, branch);
		const __m256i to0 = _mm256_max_epi8(a, b), to1 = _mm256_max_epi8(c, d);
		const uint32_t low = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpgt_epi8(b, a)));
		const uint32_t high = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpgt_epi8(d, c)));
		decisions[t] = low | static_cast<uint64_t>(high) << 32;
		const __m256i outer = _mm256_unpacklo_epi8(to0, to1), inner = _mm256_unpackhi_epi8(to0, to1);
		m0 = _mm256_permute2x128_si256(outer, inner, 0x20);
		m1 = _mm256_permute2x128_si256(outer, inner, 0x31);
		if (t % 2 == 1)
		{
			const __m256i best = _mm256_broadcastb_epi8(_mm256_castsi256_si128(m0));
			m0 = _mm256_subs_epi8(m0, best);
			m1 = _mm256_subs_epi8(m1, best);
		}
	}
	_mm256_store_si256(reinterpret_cast<__m256i*>(&metrics[0]), m0);
	_mm256_store_si256(reinterpret_cast<__m256i*>(&metrics[16]), m1);
}

// The way back

inline unsigned PlaceNow(unsigned state) { return (state & 32) | (state & 1) << 4 | (state >> 1 & 15); }

void BackNow()
{
	unsigned current = 0, byte = 0;
	for (size_t t = kBits; t-- > 0;)
	{
		const unsigned newest = current & 1;
		byte |= newest << (7 - t % 8);
		if (t % 8 == 0)
		{
			found[t / 8] = static_cast<uint8_t>(byte);
			byte = 0;
		}
		current = current >> 1 | static_cast<unsigned>(decisions[t] >> PlaceNow(current) & 1) << 5;
	}
}

// The state is kept as the place of its decision, so nothing has to be put in order. The bits come out in a word.
inline unsigned Previous(unsigned place, uint64_t decision)
{
	// place: s5 s0 s4 s3 s2 s1; the one before it: d s1 s5 s4 s3 s2
	const unsigned oldest = static_cast<unsigned>(decision >> place) & 1;
	return oldest << 5 | (place & 1) << 4 | (place >> 2 & 8) | (place >> 1 & 7);
}

void BackByPlace()
{
	unsigned place = 0;
	for (size_t byte = kBits / 8; byte-- > 0;)
	{
		unsigned bits = 0;
		for (size_t i = 8; i-- > 0;)
		{
			bits |= (place >> 4 & 1) << (7 - i);
			place = Previous(place, decisions[8 * byte + i]);
		}
		found[byte] = static_cast<uint8_t>(bits);
	}
}

// Several parts at once, each from some state beyond its end. All ways back meet after a few dozen bits. Where one
// hasn't, its part is gone through again.
template <size_t kChains, size_t kLead>
void BackInParts()
{
	constexpr size_t kPart = kBits / 8 / kChains; // bytes
	std::array<unsigned, kChains> states{}, atEnds{};
	const auto step = [](unsigned state, size_t t) { return state >> 1 | static_cast<unsigned>(decisions[t] >> PlaceNow(state) & 1) << 5; };
	for (size_t i = kLead; i-- > 0;)
#pragma GCC unroll 8
		for (size_t c = 0; c + 1 < kChains; ++c)
			states[c] = step(states[c], (c + 1) * kPart * 8 + i);
	atEnds = states;
	for (size_t byte = kPart; byte-- > 0;)
	{
		std::array<unsigned, kChains> bits{};
#pragma GCC unroll 8
		for (size_t i = 8; i-- > 0;)
#pragma GCC unroll 8
			for (size_t c = 0; c < kChains; ++c)
			{
				bits[c] |= (states[c] & 1) << (7 - i);
				states[c] = step(states[c], (c * kPart + byte) * 8 + i);
			}
#pragma GCC unroll 8
		for (size_t c = 0; c < kChains; ++c)
			found[c * kPart + byte] = static_cast<uint8_t>(bits[c]);
	}
	for (size_t c = kChains - 1; c-- > 0;)
	{
		unsigned state = states[c + 1];
		if (state == atEnds[c])
			continue;
		for (size_t byte = (c + 1) * kPart; byte-- > c * kPart;)
		{
			unsigned bits = 0;
			for (size_t i = 8; i-- > 0;)
			{
				bits |= (state & 1) << (7 - i);
				state = step(state, byte * 8 + i);
			}
			found[byte] = static_cast<uint8_t>(bits);
		}
		states[c] = state;
	}
}

// Of the decisions with 8 bits: those of all new states with a newest bit of 0 come first
void Back8()
{
	unsigned state = static_cast<unsigned>(std::max_element(reinterpret_cast<int8_t*>(metrics.data()), reinterpret_cast<int8_t*>(metrics.data()) + 64) - reinterpret_cast<int8_t*>(metrics.data()));
	for (size_t byte = kBits / 8; byte-- > 0;)
	{
		unsigned bits = 0;
		for (size_t i = 8; i-- > 0;)
		{
			bits |= (state & 1) << (7 - i);
			state = state >> 1 | static_cast<unsigned>(decisions[8 * byte + i] >> ((state & 1) << 5 | state >> 1) & 1) << 5;
		}
		found[byte] = static_cast<uint8_t>(bits);
	}
}

// Like in parts, but each state is the place of its decision
template <size_t kChains, size_t kLead>
void BackInPartsByPlace()
{
	constexpr size_t kPart = kBits / 8 / kChains; // bytes
	std::array<unsigned, kChains> places{}, atEnds{};
	for (size_t i = kLead; i-- > 0;)
#pragma GCC unroll 8
		for (size_t c = 0; c + 1 < kChains; ++c)
			places[c] = Previous(places[c], decisions[(c + 1) * kPart * 8 + i]);
	atEnds = places;
	for (size_t byte = kPart; byte-- > 0;)
	{
		std::array<unsigned, kChains> bits{};
#pragma GCC unroll 8
		for (size_t i = 8; i-- > 0;)
#pragma GCC unroll 8
			for (size_t c = 0; c < kChains; ++c)
			{
				bits[c] |= (places[c] >> 4 & 1) << (7 - i);
				places[c] = Previous(places[c], decisions[(c * kPart + byte) * 8 + i]);
			}
#pragma GCC unroll 8
		for (size_t c = 0; c < kChains; ++c)
			found[c * kPart + byte] = static_cast<uint8_t>(bits[c]);
	}
	for (size_t c = 0; c + 1 < kChains; ++c)
		redone += places[c + 1] != atEnds[c] ? 1 : 0;
}

int main()
{
	const bitstream::ConvolutionalCode code(0171, 0133, kPlaces);
	MakeSigns(0171, firstSigns);
	MakeSigns(0133, secondSigns);
	std::copy(firstSigns.begin(), firstSigns.end(), firstSigns8.begin());
	std::copy(secondSigns.begin(), secondSigns.end(), secondSigns8.begin());
	std::minstd_rand random;
	for (size_t number = 0; number < kFrames; ++number)
	{
		std::normal_distribution<float> noise(0, std::pow(10.0f, -(number % 2 == 0 ? 4.0f : 5.0f) / 20));
		Frame& frame = frames.emplace_back();
		frame.bits.resize(kBits / 8);
		for (uint8_t& byte : frame.bits)
			byte = static_cast<uint8_t>(random() >> 8);
		std::vector<uint8_t> a(kBits / 8), b(kBits / 8);
		code.Encode(frame.bits, 0, a, b);
		for (size_t t = 0; t < kBits; ++t)
		{
			const auto receive = [&](const std::vector<uint8_t>& coded, int place) -> int16_t
			{
				if (place < 0)
					return 0;
				const float value = ((coded[t / 8] >> (7 - t % 8) & 1) != 0 ? -1.0f : 1.0f) + noise(random);
				return static_cast<int16_t>(static_cast<int>(std::clamp(value * 128, -511.0f, 511.0f)) | 1);
			};
			frame.first.push_back(receive(a, kPlaces[t % 3].first));
			frame.second.push_back(receive(b, kPlaces[t % 3].second));
		}
	}
	bitstream::ViterbiDecoder now(code, kBits);
	const auto each = [](auto&& use) { return [use] { for (const Frame& frame : frames) use(frame); }; };
	const auto wrong = [&](auto&& there, auto&& back)
	{
		std::array<size_t, 2> count{};
		for (size_t number = 0; number < kFrames; ++number)
		{
			there(frames[number]);
			back();
			for (size_t i = 0; i < kBits / 8; ++i)
				count[number % 2] += static_cast<size_t>(std::popcount(static_cast<unsigned>(found[i] ^ frames[number].bits[i])));
		}
		std::printf("%zu and %zu wrong bits\n", count[0], count[1]);
	};
	wrong([&](const Frame& f) { now.Decode({f.first, f.second}, {}, {}, found.Span().first(kBits / 8)); }, [] {});
	wrong(There<false>, BackNow);
	wrong(There<true>, BackNow);
	wrong(There<true>, BackInParts<4, 64>);
	std::puts("8 bits:");
	wrong(There8<4>, Back8);
	wrong(There8<3, 20>, Back8);
	wrong(There8<3, 16>, Back8);

	const double units = kFrames * kBits;
	harness::Compare("the way there, for each bit", {
		{"now, with the way back", each([&](const Frame& f) { now.Decode({f.first, f.second}, {}, {}, found.Span().first(kBits / 8)); })},
		{"a copy, 16 bits", each(There<false>)},
		{"16 bits, branches by a shuffle", each(There<true>)},
		{"8 bits", each(There8<4>)},
	}, units, 20);
	There<false>(frames[0]);
	const auto often = [](auto&& back) { return [back] { for (size_t i = 0; i < kFrames; ++i) back(); }; };
	harness::Compare("the way back, for each bit", {
		{"now", often(BackNow)},
		{"in the order of the decisions", often(BackByPlace)},
		{"2 parts at once", often(BackInParts<2, 64>)},
		{"4 parts", often(BackInParts<4, 64>)},
		{"4 parts, 96 bits of lead", often(BackInParts<4, 96>)},
		{"3 parts, 96 bits of lead", often(BackInParts<3, 96>)},
		{"4 parts, 96 bits, by place", often(BackInPartsByPlace<4, 96>)},
		{"4 parts, 128 bits, by place", often(BackInPartsByPlace<4, 128>)},
		{"8 parts", often(BackInParts<8, 64>)},
	}, units, 20);
}
