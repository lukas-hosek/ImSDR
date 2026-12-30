// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Variants of the carrier search, over a whole window: the FFT alone, and all of it

#include "Harness.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/CarrierSearch.hpp"
#include "dsp/Fft.hpp"

#include <array>
#include <cmath>
#include <complex>
#include <random>
#include <vector>

using base::Float8;
using Complex = std::complex<float>;

constexpr size_t kSamples = 349'525;
base::AlignedBuffer<Complex> samples;
base::AlignedBuffer<Complex, base::kPageSize> transform(32'768), raised(kSamples / 2 + 64), even(8192), odd(8192);
std::vector<float> window(32'768, 0.5f), powers(32'768);

inline Float8 Raise(const Complex* source, Float8 scale)
{
	const Float8 x = Float8::Load(source) * scale;
	const Float8 square = ComplexMultiply(x, x);
	return ComplexMultiply(square, square);
}

// The fourth power at half the rate, with a filter of 7 taps
void RaiseAndHalve()
{
	const Float8 scale(1.0f), half(0.5f), near(0.29f), far(-0.045f);
	// x[2n] / 2 + near * (x[2n - 1] + x[2n + 1]) + far * (x[2n - 3] + x[2n + 3])
	Float8 beforeOdd;
	auto [e, o] = SplitEvenOdd(Raise(&samples[0], scale), Raise(&samples[4], scale));
	for (size_t i = 8; i + 8 <= kSamples; i += 8)
	{
		const auto [nextE, nextO] = SplitEvenOdd(Raise(&samples[i], scale), Raise(&samples[i + 4], scale));
		// Odd ones at a distance of -2, -1 and 1 from those of o, four at a time
		const __m256i a = _mm256_castps_si256(beforeOdd.Value()), b = _mm256_castps_si256(o.Value()), c = _mm256_castps_si256(nextO.Value());
		const __m256i ab = _mm256_permute2x128_si256(a, b, 0x21), bc = _mm256_permute2x128_si256(b, c, 0x21);
		const Float8 minus2(_mm256_castsi256_ps(ab)), minus1(_mm256_castsi256_ps(_mm256_alignr_epi8(b, ab, 8)));
		const Float8 plus1(_mm256_castsi256_ps(_mm256_alignr_epi8(bc, b, 8)));
		MultiplyAdd(minus1 + o, near, MultiplyAdd(minus2 + plus1, far, e * half)).Store(&raised[i / 2 - 4]);
		beforeOdd = o;
		e = nextE;
		o = nextO;
	}
}

template <size_t kSize>
void Spectra(dsp::Fft& fft, const Complex* input, size_t count)
{
	for (size_t start = 0; start + kSize <= count; start += kSize / 2)
	{
		for (size_t i = 0; i < kSize; i += 4)
			(Float8::Load(input + start + i) * Float8::RepeatPairs(&window[i])).Store(&transform[i]);
		fft.Forward({transform.Data(), kSize});
		for (size_t i = 0; i < kSize; i += 8)
			(Float8::Load(&powers[i]) + ComplexPowers(Float8::Load(&transform[i]), Float8::Load(&transform[i + 4]))).Store(&powers[i]);
	}
}

int main()
{
	samples.Reset(kSamples + 64);
	std::minstd_rand random;
	std::normal_distribution<float> noise(0, std::sqrt(0.5f));
	for (Complex& sample : samples.Span())
		sample = {noise(random), noise(random)};
	dsp::Fft fft32(32'768), fft16(16'384), fft8(8192), fft4(4096), fft2(2048), fft1(1024);
	const auto transforms = [](dsp::Fft& fft)
	{
		return [&fft]
		{
			std::copy_n(samples.Data(), fft.Size(), transform.Data());
			for (int i = 0; i < 4; ++i)
				fft.Forward(transform.Span().first(fft.Size()));
		};
	};
	for (dsp::Fft* fft : {&fft32, &fft16, &fft8, &fft4, &fft2, &fft1})
		harness::Compare(("an FFT of " + std::to_string(fft->Size()) + ", for each sample").c_str(), {{"now", transforms(*fft)}}, 4.0 * static_cast<double>(fft->Size()), 50);

	dsp::CarrierSearch now(4, 0.0536, 32'768), smaller(4, 0.0536, 8192);
	harness::Compare("the whole search, for each sample of the window", {
		{"now", [&] { now.Find(samples.Span().first(kSamples)); }},
		{"the same with 8192", [&] { smaller.Find(samples.Span().first(kSamples)); }},
		{"only raising and halving", RaiseAndHalve},
		{"halved, 16384", [&] { RaiseAndHalve(); Spectra<16'384>(fft16, raised.Data(), kSamples / 2); }},
		{"halved, 8192", [&] { RaiseAndHalve(); Spectra<8192>(fft8, raised.Data(), kSamples / 2); }},
		{"halved, 4096", [&] { RaiseAndHalve(); Spectra<4096>(fft4, raised.Data(), kSamples / 2); }},
		{"halved, 2048", [&] { RaiseAndHalve(); Spectra<2048>(fft2, raised.Data(), kSamples / 2); }},
	}, kSamples, 20);
}
