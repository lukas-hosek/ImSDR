// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// The smaller hotspots: the stereo decoder's mixer, the bank of tones of the tone squelch, and the magnitude
#include "Harness.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/ToneSquelch.hpp"

#include <array>
#include <cmath>
#include <memory>
#include <numbers>

using base::Float8;
using harness::Complex;
using Double = std::complex<double>;

constexpr size_t kPiece = 32;
constexpr double kStep = 2 * std::numbers::pi * 19'000 / 384'000;

// One piece of 32 samples: mixes the pilot down, and makes left and right. Returns the mixed pilot's sum.
struct Baseline
{
	static Double Run(const float* levels, Complex* channels, double phase, float& blend, float blendStep)
	{
		Double oscillator = std::polar(1.0, phase);
		const Double rotation = std::polar(1.0, kStep);
		Double mixed = 0;
		for (size_t i = 0; i < kPiece; ++i)
		{
			const float level = levels[i];
			mixed += static_cast<double>(level) * std::conj(oscillator);
			const auto doubled = static_cast<float>(4 * oscillator.imag() * oscillator.real());
			blend = std::clamp(blend + blendStep, 0.0f, 1.0f);
			const float difference = blend * 1.002f * doubled * level;
			channels[i] = {level + difference, level - difference};
			oscillator *= rotation;
		}
		return mixed;
	}
};

// The same in single precision, one after the other
struct SingleScalar
{
	static Double Run(const float* levels, Complex* channels, double phase, float& blend, float blendStep)
	{
		const Complex first(std::polar(1.0, phase));
		const Complex rotation(std::polar(1.0, kStep));
		float real = first.real(), imaginary = first.imag();
		float mixedReal = 0, mixedImaginary = 0;
		for (size_t i = 0; i < kPiece; ++i)
		{
			const float level = levels[i];
			mixedReal += level * real;
			mixedImaginary -= level * imaginary;
			blend = std::clamp(blend + blendStep, 0.0f, 1.0f);
			const float difference = blend * 1.002f * 4 * real * imaginary * level;
			channels[i] = {level + difference, level - difference};
			const float next = real * rotation.real() - imaginary * rotation.imag();
			imaginary = real * rotation.imag() + imaginary * rotation.real();
			real = next;
		}
		return {mixedReal, mixedImaginary};
	}
};

inline void StoreJoined(Float8 real, Float8 imaginary, Complex* output)
{
	const __m256 low = _mm256_unpacklo_ps(real.Value(), imaginary.Value());
	const __m256 high = _mm256_unpackhi_ps(real.Value(), imaginary.Value());
	Float8(_mm256_permute2f128_ps(low, high, 0x20)).Store(output);
	Float8(_mm256_permute2f128_ps(low, high, 0x31)).Store(output + 4);
}

// Eight samples at once. The oscillator of the first eight comes from the powers of the rotation, and from there on all
// eight turn by its eighth power.
struct EightAtOnce
{
	static Double Run(const float* levels, Complex* channels, double phase, float& blend, float blendStep)
	{
		const Double rotation = std::polar(1.0, kStep);
		alignas(32) std::array<float, 8> reals, imaginaries;
		Double oscillator = std::polar(1.0, phase);
		Double power = 1;
		for (size_t i = 0; i < 8; ++i)
		{
			const Double value = {oscillator.real() * power.real() - oscillator.imag() * power.imag(),
				oscillator.real() * power.imag() + oscillator.imag() * power.real()};
			reals[i] = static_cast<float>(value.real());
			imaginaries[i] = static_cast<float>(value.imag());
			power = {power.real() * rotation.real() - power.imag() * rotation.imag(),
				power.real() * rotation.imag() + power.imag() * rotation.real()};
		}
		const Float8 turnReal(static_cast<float>(power.real()));
		const Float8 turnImaginary(static_cast<float>(power.imag()));
		return Mix(levels, channels, Float8::Load(reals.data()), Float8::Load(imaginaries.data()), turnReal, turnImaginary,
			blend, blendStep);
	}

	static Double Mix(const float* levels, Complex* channels, Float8 real, Float8 imaginary, Float8 turnReal,
		Float8 turnImaginary, float& blend, float blendStep)
	{
		alignas(32) static constexpr std::array<float, 8> kCount = {1, 2, 3, 4, 5, 6, 7, 8};
		const Float8 steps = Float8(blendStep) * Float8::Load(kCount.data());
		Float8 blends = Float8(blend) + steps;
		const Float8 blendStep8(8 * blendStep);
		Float8 mixedReal, mixedImaginary;
		for (size_t i = 0; i < kPiece; i += 8)
		{
			const Float8 level = Float8::Load(levels + i);
			mixedReal = MultiplyAdd(level, real, mixedReal);
			mixedImaginary = MultiplyAdd(level, imaginary, mixedImaginary);
			const Float8 limited = Min(Max(blends, Float8(0.0f)), Float8(1.0f));
			const Float8 difference = limited * Float8(4 * 1.002f) * real * imaginary * level;
			StoreJoined(level + difference, level - difference, channels + i);
			const Float8 next = real * turnReal - imaginary * turnImaginary;
			imaginary = MultiplyAdd(real, turnImaginary, imaginary * turnReal);
			real = next;
			blends += blendStep8;
		}
		blend = std::clamp(blend + kPiece * blendStep, 0.0f, 1.0f);
		return {mixedReal.Sum(), -mixedImaginary.Sum()};
	}
};

// The tones: the baseline with one after the other, and eight tones at once
struct ToneBaseline
{
	std::array<double, 51> phases = {};
	std::array<Double, 51> first = {}, second = {};
	double share = 1 - std::exp(-2 * std::numbers::pi * 1.5 / 1200);

	void Run(Complex sample, float* amplitudes)
	{
		for (size_t i = 0; i < 51; ++i)
		{
			phases[i] = std::remainder(phases[i] + dsp::kCtcssTones[i] / 1200, 1.0);
			const Double mixed = Double(sample) * std::polar(1.0, -2 * std::numbers::pi * phases[i]);
			first[i] += share * (mixed - first[i]);
			second[i] += share * (first[i] - second[i]);
			amplitudes[i] = static_cast<float>(2 * std::abs(second[i]));
		}
	}
};

struct ToneEightAtOnce
{
	using Row = std::array<float, 56>;
	alignas(32) Row real, imaginary, turnReal = {}, turnImaginary = {}, firstReal = {}, firstImaginary = {}, secondReal = {},
		secondImaginary = {};
	float share = static_cast<float>(1 - std::exp(-2 * std::numbers::pi * 1.5 / 1200));

	ToneEightAtOnce()
	{
		real.fill(1);
		imaginary.fill(0);
		for (size_t i = 0; i < 51; ++i)
		{
			const Double turn = std::polar(1.0, -2 * std::numbers::pi * dsp::kCtcssTones[i] / 1200);
			turnReal[i] = static_cast<float>(turn.real());
			turnImaginary[i] = static_cast<float>(turn.imag());
		}
	}

	void Run(Complex sample, float* amplitudes)
	{
		const Float8 in(sample.real());
		const Float8 shares(share);
		for (size_t i = 0; i < 56; i += 8)
		{
			const Float8 r = Float8::Load(&real[i]), m = Float8::Load(&imaginary[i]);
			const Float8 tr = Float8::Load(&turnReal[i]), tm = Float8::Load(&turnImaginary[i]);
			Float8 nr = r * tr - m * tm;
			Float8 nm = MultiplyAdd(r, tm, m * tr);
			// Back to a length of 1, one step of Newton's method
			const Float8 scale = Float8(1.5f) - Float8(0.5f) * MultiplyAdd(nr, nr, nm * nm);
			nr = nr * scale;
			nm = nm * scale;
			nr.Store(&real[i]);
			nm.Store(&imaginary[i]);
			const auto smooth = [&](Row& row, Float8 value)
			{
				const Float8 last = Float8::Load(&row[i]);
				const Float8 next = MultiplyAdd(shares, value - last, last);
				next.Store(&row[i]);
				return next;
			};
			const Float8 a = smooth(secondReal, smooth(firstReal, in * nr));
			const Float8 b = smooth(secondImaginary, smooth(firstImaginary, in * nm));
			(Float8(4.0f) * MultiplyAdd(a, a, b * b)).Store(amplitudes + i);
		}
	}
};

int main()
{
	harness::Pin(0);
	base::FlushTinyNumbersToZero();
	constexpr size_t kSamples = kPiece * 60;
	std::vector<float> levels(kSamples);
	for (size_t i = 0; i < kSamples; ++i)
		levels[i] = static_cast<float>(0.09 * std::sin(kStep * static_cast<double>(i)) + 0.4 * std::sin(0.013 * static_cast<double>(i)));
	std::vector<Complex> channels(kSamples), exact(kSamples);

	const auto run = [&]<class T>(T, std::vector<Complex>& output)
	{
		float blend = 0;
		Double sum = 0;
		for (size_t i = 0; i < kSamples; i += kPiece)
			sum += T::Run(&levels[i], &output[i], std::remainder(kStep * static_cast<double>(i), 2 * std::numbers::pi), blend, 0.0013f);
		return sum;
	};
	const Double exactSum = run(Baseline(), exact);
	const auto report = [&](const char* name, Double sum)
	{
		double error = 0;
		for (size_t i = 0; i < kSamples; ++i)
			error = std::max(error, std::abs(Double(channels[i]) - Double(exact[i])));
		std::printf("%s: highest error of a sample %.1e, of the pilot %.1e\n", name, error, std::abs(sum - exactSum) / kSamples);
	};
	report("B", run(SingleScalar(), channels));
	report("C", run(EightAtOnce(), channels));
	std::vector<harness::Variant> list;
	list.push_back({"A baseline, double, one at a time", [&] { run(Baseline(), channels); }});
	list.push_back({"B single precision", [&] { run(SingleScalar(), channels); }});
	list.push_back({"C eight samples at once", [&] { run(EightAtOnce(), channels); }});
	harness::Compare("Stereo, cycles per sample at 384 kHz", list, kSamples, 384e3, 300);

	// A tone that is there from the start, for 100 s
	const auto baseline = std::make_unique<ToneBaseline>();
	const auto eight = std::make_unique<ToneEightAtOnce>();
	std::array<float, 56> a, b;
	double highest = 0;
	for (int n = 0; n < 120'000; ++n)
	{
		const Complex sample(static_cast<float>(0.1 * std::sin(2 * std::numbers::pi * 100 / 1200 * n) + 0.02 * std::sin(n * 0.7)));
		baseline->Run(sample, a.data());
		eight->Run(sample, b.data());
		for (size_t i = 0; i < 51; ++i)
			highest = std::max(highest, std::abs(static_cast<double>(a[i]) - std::sqrt(static_cast<double>(b[i]))));
	}
	std::printf("\nTones: highest difference of an amplitude %.1e, of 0.1\n", highest);
	list.clear();
	list.push_back({"A baseline, one tone at a time", [&] { for (int i = 0; i < 100; ++i) baseline->Run({0.1f, 0}, a.data()); }});
	list.push_back({"B eight tones at once", [&] { for (int i = 0; i < 100; ++i) eight->Run({0.1f, 0}, b.data()); }});
	harness::Compare("Tone squelch, cycles per sample at 1200 Hz", list, 100, 1200, 300);

	std::vector<float> magnitudes(kSamples);
	list.clear();
	list.push_back({"A std::abs", [&] { for (size_t i = 0; i < kSamples; ++i) magnitudes[i] = std::abs(channels[i]); }});
	list.push_back({"B root of the power", [&] { for (size_t i = 0; i < kSamples; ++i) magnitudes[i] = std::sqrt(std::norm(channels[i])); }});
	harness::Compare("Magnitude, cycles per number", list, kSamples, 48e3, 300);
}
