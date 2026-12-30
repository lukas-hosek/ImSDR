// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Variants of the equalizer's three loops, for chunks of 1024 symbols out of a whole window. 25 coefficients.

#include "Harness.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/SymbolEqualizer.hpp"

#include <array>
#include <cmath>
#include <complex>
#include <random>
#include <span>
#include <utility>

using base::Float8;
using Complex = std::complex<float>;

constexpr size_t kLength = 25;
constexpr size_t kReach = 12;
constexpr size_t kChunk = 1024; // symbols
constexpr size_t kSymbols = 170 * kChunk;

alignas(64) std::array<float, kLength> realTaps, imaginaryTaps;

// One load for both sums. GCC would put it into both multiplications, and then loading becomes the limit.
inline void AddBoth(const Complex* source, Float8 a, Float8 b, Float8& first, Float8& second)
{
	__m256 loaded = _mm256_loadu_ps(reinterpret_cast<const float*>(source));
#ifndef FOLD
	asm("" : "+x"(loaded));
#endif
	const Float8 values(loaded);
	first = MultiplyAdd(values, a, first);
	second = MultiplyAdd(values, b, second);
}

// Even and odd samples apart, from the first one that the filter of the first symbol needs
struct Parts
{
	alignas(4096) std::array<Complex, 1536> even;
	alignas(4096) std::array<Complex, 1536> odd;
	void Fill(const Complex* first, size_t symbols)
	{
		for (size_t i = 0; i < symbols + kReach + 1; i += 4)
		{
			const auto [e, o] = SplitEvenOdd(Float8::Load(first + 2 * i), Float8::Load(first + 2 * i + 4));
			e.Store(&even[i]);
			o.Store(&odd[i]);
		}
	}
};
Parts parts;

template <size_t kVectors>
void EqualizeSplit(const Complex* samples, size_t symbols, Complex* out)
{
	parts.Fill(samples - kReach, symbols);
	for (size_t i = 0; i < symbols; i += 4 * kVectors)
	{
		std::array<Float8, kVectors> real, imaginary;
		const auto add = [&](const Complex* source, size_t tap)
		{
			const Float8 r(realTaps[tap]), m(imaginaryTaps[tap]);
			[&]<size_t... v>(std::index_sequence<v...>)
			{
				(AddBoth(source + 4 * v, r, m, real[v], imaginary[v]), ...);
			}(std::make_index_sequence<kVectors>());
		};
		for (size_t k = 0; k < kReach; ++k)
		{
			add(&parts.even[i + k], 2 * k);
			add(&parts.odd[i + k], 2 * k + 1);
		}
		add(&parts.even[i + kReach], 2 * kReach);
		for (size_t v = 0; v < kVectors; ++v)
			AddTimesI(real[v], imaginary[v]).Store(out + i + 4 * v);
	}
}

// Real and imaginary parts apart as well: no shuffle at all in the filter, and eight symbols in a vector
struct Planes
{
	alignas(4096) std::array<std::array<float, 1024 + 512>, 4> p; // even real, even imaginary, odd real, odd imaginary
};
Planes planes;

template <size_t kVectors>
void EqualizePlanes(const Complex* samples, size_t symbols, Complex* out)
{
	const Complex* const first = samples - kReach;
	for (size_t i = 0; i < symbols + kReach + 1; i += 8)
	{
		const auto [e0, o0] = SplitEvenOdd(Float8::Load(first + 2 * i), Float8::Load(first + 2 * i + 4));
		const auto [e1, o1] = SplitEvenOdd(Float8::Load(first + 2 * i + 8), Float8::Load(first + 2 * i + 12));
		const auto [er, ei] = SplitRealImaginary(e0, e1);
		const auto [oR, oi] = SplitRealImaginary(o0, o1);
		er.Store(&planes.p[0][i]); ei.Store(&planes.p[1][i]); oR.Store(&planes.p[2][i]); oi.Store(&planes.p[3][i]);
	}
	for (size_t i = 0; i < symbols; i += 8 * kVectors)
	{
		std::array<Float8, kVectors> real, imaginary;
		const auto add = [&](size_t plane, size_t place, size_t tap)
		{
			const Float8 r(realTaps[tap]), m(imaginaryTaps[tap]);
			for (size_t v = 0; v < kVectors; ++v)
			{
				__m256 a0 = _mm256_loadu_ps(&planes.p[plane][place + 8 * v]), b0 = _mm256_loadu_ps(&planes.p[plane + 1][place + 8 * v]);
				asm("" : "+x"(a0), "+x"(b0));
				const Float8 a(a0), b(b0);
				real[v] = Float8(_mm256_fnmadd_ps(b.Value(), m.Value(), MultiplyAdd(a, r, real[v]).Value()));
				imaginary[v] = MultiplyAdd(b, r, MultiplyAdd(a, m, imaginary[v]));
			}
		};
		for (size_t k = 0; k < kReach; ++k)
		{
			add(0, i + k, 2 * k);
			add(2, i + k, 2 * k + 1);
		}
		add(0, i + kReach, 2 * kReach);
		for (size_t v = 0; v < kVectors; ++v)
		{
			const auto [a, b] = JoinRealImaginary(real[v], imaginary[v]);
			a.Store(out + i + 8 * v);
			b.Store(out + i + 8 * v + 4);
		}
	}
}

// As it is in src/, with several symbols side by side for both sums
__attribute__((target("avx512f,avx512vl,avx512dq"))) void EqualizeSplit512(const Complex* samples, size_t symbols, Complex* out)
{
	parts.Fill(samples - kReach, symbols);
	for (size_t i = 0; i < symbols; i += 32)
	{
		__m512 real[4], imaginary[4];
		for (int v = 0; v < 4; ++v)
			real[v] = imaginary[v] = _mm512_setzero_ps();
		for (size_t tap = 0; tap < kLength; ++tap)
		{
			const Complex* const source = (tap % 2 == 0 ? parts.even.data() : parts.odd.data()) + i + tap / 2;
			const __m512 r = _mm512_set1_ps(realTaps[tap]), m = _mm512_set1_ps(imaginaryTaps[tap]);
#pragma GCC unroll 4
			for (int v = 0; v < 4; ++v)
			{
				__m512 x = _mm512_loadu_ps(source + 8 * v);
				asm("" : "+v"(x));
				real[v] = _mm512_fmadd_ps(x, r, real[v]);
				imaginary[v] = _mm512_fmadd_ps(x, m, imaginary[v]);
			}
		}
		for (int v = 0; v < 4; ++v)
			_mm512_storeu_ps(out + i + 8 * v, _mm512_fmaddsub_ps(real[v], _mm512_set1_ps(1), _mm512_permute_ps(imaginary[v], 0b10110001)));
	}
}

// Sums of samples[i + k] * symbol[i], for all k
std::array<Complex, 28> correlation;

void CorrelateNow(const Complex* samples, const Complex* symbols, size_t count)
{
	for (size_t begin = 0; begin < count; begin += 256)
		for (size_t k = 0; k < kLength; k += 4)
		{
			Float8 reals, imaginaries;
			for (size_t i = begin; i < begin + 256; ++i)
			{
				const Float8 values = Float8::Load(samples + 2 * i + k);
				reals = MultiplyAdd(values, Float8(symbols[i].real()), reals);
				imaginaries = MultiplyAdd(values, Float8(symbols[i].imag()), imaginaries);
			}
			(Float8::Load(&correlation[k]) + SubtractTimesI(reals, imaginaries)).Store(&correlation[k]);
		}
}

template <size_t kAtOnce>
void CorrelateSeveral(const Complex* samples, const Complex* symbols, size_t count)
{
	for (size_t begin = 0; begin < count; begin += 256)
	{
		const auto part = [&]<size_t... v>(size_t k, std::index_sequence<v...>)
		{
			std::array<Float8, sizeof...(v)> reals, imaginaries;
			for (size_t i = begin; i < begin + 256; ++i)
			{
				const Float8 r(symbols[i].real()), m(symbols[i].imag());
				(AddBoth(samples + 2 * i + k + 4 * v, r, m, reals[v], imaginaries[v]), ...);
			}
			((Float8::Load(&correlation[k + 4 * v]) + SubtractTimesI(reals[v], imaginaries[v])).Store(&correlation[k + 4 * v]), ...);
		};
		size_t k = 0;
		for (; k + kAtOnce <= 7; k += kAtOnce)
			part(4 * k, std::make_index_sequence<kAtOnce>());
		if constexpr (kAtOnce == 4)
			part(4 * k, std::make_index_sequence<3>());
		else if constexpr (kAtOnce == 3 || kAtOnce == 2)
			part(4 * k, std::make_index_sequence<1>());
	}
}

// By tap, over four symbols at once, from the parts that the filter has just used
template <size_t kTaps>
void CorrelateSplit(const Complex* samples, const Complex* symbols, size_t count)
{
	parts.Fill(samples, count);
	const auto part = [&]<size_t... t>(const Complex* source, size_t firstTap, std::index_sequence<t...>)
	{
		std::array<Float8, sizeof...(t)> straight, crossed;
		for (size_t i = 0; i < count; i += 4)
		{
			const Float8 d = Float8::Load(symbols + i);
			const Float8 s = SwapRealImaginary(d);
			(AddBoth(source + i + t, d, s, straight[t], crossed[t]), ...);
		}
		((correlation[firstTap + 2 * t] += Complex(straight[t].Sum(), crossed[t].ComplexSum().real() - crossed[t].ComplexSum().imag())), ...);
	};
	size_t k = 0;
	for (; k + kTaps <= 12; k += kTaps)
	{
		part(&parts.even[k], 2 * k, std::make_index_sequence<kTaps>());
		part(&parts.odd[k], 2 * k + 1, std::make_index_sequence<kTaps>());
	}
	part(&parts.even[12], 24, std::make_index_sequence<1>());
}

// Products of samples with those further on, for all distances
std::array<Float8, 2 * kLength> products;

void CovarianceNow(const Complex* samples, size_t count)
{
	for (size_t begin = 0; begin < count; begin += 1024)
		for (size_t distance = 0; distance < kLength; ++distance)
		{
			std::array<Float8, 2> straight, crossed;
			for (size_t n = begin; n < begin + 1024; n += 8)
				for (size_t half = 0; half < 2; ++half)
				{
					const Float8 a = Float8::Load(samples + n + 4 * half);
					const Float8 b = Float8::Load(samples + n + 4 * half + distance);
					straight[half] = MultiplyAdd(a, b, straight[half]);
					crossed[half] = MultiplyAdd(a, SwapRealImaginary(b), crossed[half]);
				}
			products[2 * distance] += straight[0] + straight[1];
			products[2 * distance + 1] += crossed[0] + crossed[1];
		}
}

template <size_t kDistances>
void CovarianceSeveral(const Complex* samples, size_t count)
{
	const auto part = [&]<size_t... d>(size_t begin, size_t distance, std::index_sequence<d...>)
	{
		std::array<Float8, sizeof...(d)> straight, crossed;
		for (size_t n = begin; n < begin + 1024; n += 4)
		{
			const Float8 a = Float8::Load(samples + n);
			const Float8 swapped = SwapRealImaginary(a);
			(AddBoth(samples + n + distance + d, a, swapped, straight[d], crossed[d]), ...);
		}
		((products[2 * (distance + d)] += straight[d], products[2 * (distance + d) + 1] += crossed[d]), ...);
	};
	for (size_t begin = 0; begin < count; begin += 1024)
	{
		size_t distance = 0;
		for (; distance + kDistances <= kLength; distance += kDistances)
			part(begin, distance, std::make_index_sequence<kDistances>());
		for (; distance < kLength; ++distance)
			part(begin, distance, std::make_index_sequence<1>());
	}
}

int main()
{
	std::minstd_rand random;
	std::normal_distribution<float> noise(0, 0.7f);
	base::AlignedBuffer<Complex> samples(2 * kSymbols + 256);
	base::AlignedBuffer<Complex> symbols(kSymbols + 64), others(kSymbols + 64);
	for (Complex& sample : samples.Span())
		sample = {noise(random), noise(random)};
	for (size_t i = 0; i < kLength; ++i)
	{
		realTaps[i] = noise(random);
		imaginaryTaps[i] = noise(random);
	}
	// Every fourth chunk, as in the first rounds
	const auto all = [&](auto&& use)
	{
		return [&, use] { for (size_t c = 0; c < kSymbols; c += 4 * kChunk) use(&samples[2 * c + 16], &symbols[c]); };
	};
	const double units = std::ceil(kSymbols / (4.0 * kChunk)) * kChunk;
	const dsp::SymbolEqualizer now(6);

	EqualizeSplit<4>(&samples[16], kChunk, symbols.Data());
	const auto check = [&](const char* name, auto&& use)
	{
		use(&samples[16], kChunk, others.Data());
		float worst = 0;
		for (size_t i = 0; i < kChunk; ++i)
			worst = std::max(worst, std::abs(others[i] - symbols[i]));
		if (worst > 1e-4f)
			std::printf("%s differs by %g\n", name, worst);
	};
	check("planes", EqualizePlanes<3>);
	check("512", EqualizeSplit512);

	harness::Compare("filter, for each symbol", {
		{"now", all([&](auto s, auto y) { now.Equalize({s, 2 * kChunk}, {y, kChunk}); })},
		{"even and odd apart, 2 vectors", all([](auto s, auto y) { EqualizeSplit<2>(s, kChunk, y); })},
		{"3 vectors", all([](auto s, auto y) { EqualizeSplit<3>(s, kChunk, y); })},
		{"4 vectors", all([](auto s, auto y) { EqualizeSplit<4>(s, kChunk, y); })},
		{"6 vectors", all([](auto s, auto y) { EqualizeSplit<6>(s, kChunk, y); })},
		{"real and imaginary apart too, 2 vectors", all([](auto s, auto y) { EqualizePlanes<2>(s, kChunk, y); })},
		{"3 vectors", all([](auto s, auto y) { EqualizePlanes<3>(s, kChunk, y); })},
		{"4 vectors", all([](auto s, auto y) { EqualizePlanes<4>(s, kChunk, y); })},
		{"even and odd apart, AVX-512, 4 vectors", all([](auto s, auto y) { EqualizeSplit512(s, kChunk, y); })},
	}, units);
	harness::Compare("samples with symbols, for each symbol", {
		{"now", all([](auto s, auto y) { CorrelateNow(s, y, kChunk); })},
		{"2 vectors at once", all([](auto s, auto y) { CorrelateSeveral<2>(s, y, kChunk); })},
		{"3 vectors at once", all([](auto s, auto y) { CorrelateSeveral<3>(s, y, kChunk); })},
		{"4 vectors at once", all([](auto s, auto y) { CorrelateSeveral<4>(s, y, kChunk); })},
		{"7 vectors at once", all([](auto s, auto y) { CorrelateSeveral<7>(s, y, kChunk); })},
		{"by tap, 4 taps at once", all([](auto s, auto y) { CorrelateSplit<4>(s, y, kChunk); })},
		{"by tap, 6 taps at once", all([](auto s, auto y) { CorrelateSplit<6>(s, y, kChunk); })},
	}, units);
	harness::Compare("samples with samples, for each symbol", {
		{"now", all([](auto s, auto) { CovarianceNow(s, 2 * kChunk); })},
		{"2 distances at once", all([](auto s, auto) { CovarianceSeveral<2>(s, 2 * kChunk); })},
		{"4 distances at once", all([](auto s, auto) { CovarianceSeveral<4>(s, 2 * kChunk); })},
		{"5 distances at once", all([](auto s, auto) { CovarianceSeveral<5>(s, 2 * kChunk); })},
		{"6 distances at once", all([](auto s, auto) { CovarianceSeveral<6>(s, 2 * kChunk); })},
	}, units);
	volatile float keep = correlation[3].real() + products[7].Sum();
	static_cast<void>(keep);
}
