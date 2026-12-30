// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Variants of what is done to a window before the markers are looked for: shift, matched filter, power normalizer

#include "Harness.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"
#include "dsp/FirFilter.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/PowerNormalizer.hpp"

#include <array>
#include <cmath>
#include <complex>
#include <random>
#include <vector>

using base::Float8;
using Complex = std::complex<float>;

constexpr size_t kSamples = 349'525;
constexpr size_t kReach = 1365;
constexpr size_t kDelay = 16;
constexpr size_t kBlock = 16;
constexpr size_t kReachBlocks = (2 * kReach / kBlock + 1) / 2;

base::AlignedBuffer<Complex> window(kSamples + 64), work(kSamples + 64), expected(kSamples + 64);
std::vector<double> sums(kSamples / kBlock + 4); // of the powers of all blocks before each one
std::vector<float> gains(kSamples / kBlock + 4); // at the start of each block

inline float PowerOfBlock(const Complex* source)
{
	Float8 a, b;
	for (size_t i = 0; i < kBlock; i += 8)
	{
		const Float8 x = Float8::Load(source + i), y = Float8::Load(source + i + 4);
		a = MultiplyAdd(x, x, a);
		b = MultiplyAdd(y, y, b);
	}
	return (a + b).Sum();
}

// The level in the middle between two blocks comes from as many of them on both sides
inline float GainBefore(size_t block, size_t blocks)
{
	const size_t first = block - std::min(block, kReachBlocks), end = std::min(block + kReachBlocks, blocks);
	const double power = (sums[end] - sums[first]) / static_cast<double>(2 * kReachBlocks * kBlock);
	return 1 / std::sqrt(std::max(static_cast<float>(power), 1e-12f));
}

// Between the starts of two blocks, the gain is a line
inline void ApplyBlock(Complex* samples, float gain, float next)
{
	const Float8 ramp(_mm256_setr_ps(0, 0, 1, 1, 2, 2, 3, 3));
	const float step = (next - gain) / kBlock;
	Float8 factor = MultiplyAdd(ramp, Float8(step), Float8(gain));
	for (size_t i = 0; i < kBlock; i += 4)
	{
		(Float8::Load(samples + i) * factor).Store(samples + i);
		factor = factor + Float8(4 * step);
	}
}

void NormalizeInBlocks(Complex* samples, size_t count)
{
	const size_t blocks = (count + kBlock - 1) / kBlock;
	double sum = 0;
	for (size_t block = 0; block < blocks; ++block)
	{
		sums[block] = sum;
		sum += static_cast<double>(PowerOfBlock(samples + block * kBlock));
	}
	sums[blocks] = sum;
	float gain = GainBefore(0, blocks);
	for (size_t block = 0; block < blocks; ++block)
	{
		const float next = GainBefore(block + 1, blocks);
		ApplyBlock(samples + block * kBlock, gain, next);
		gain = next;
	}
}

int main()
{
	std::minstd_rand random;
	std::normal_distribution<float> noise(0, std::sqrt(0.5f));
	for (Complex& sample : window.Span())
		sample = {noise(random), noise(random)};
	dsp::FrequencyShifter shifter(4.667e6);
	shifter.SetShift(-123e3);
	const auto makeFilter = [](size_t length)
	{
		dsp::FirFilter filter(length);
		const std::vector<float> taps = dsp::DesignRootRaisedCosine(0.6, 2, length);
		filter.SetCoefficients(std::vector<Complex>(taps.begin(), taps.end()));
		return filter;
	};
	dsp::FirFilter filter = makeFilter(33), filter25 = makeFilter(25), filter21 = makeFilter(21);
	dsp::PowerNormalizer normalizer(kReach, kSamples);
	const std::span<Complex> all = work.Span().first(kSamples + kDelay), signal = all.subspan(kDelay);
	const auto shift = [&] { shifter.Process(window.Span().first(kSamples), work.Data()); };
	const auto inPieces = [&](dsp::FirFilter& filter, size_t piece, auto&& after)
	{
		for (size_t i = 0; i < all.size(); i += piece)
		{
			const std::span<Complex> part = all.subspan(i, std::min(piece, all.size() - i));
			shifter.Process(window.Span().subspan(i, part.size()), part.data());
			filter.Process(part);
			after(i + part.size());
		}
	};
	const auto nothing = [](size_t) {};
	// The blocks whose neighbours are all there are done while they are still in the cache
	const auto onePass = [&](dsp::FirFilter& filter, size_t piece)
	{
		const size_t blocks = signal.size() / kBlock;
		size_t measured = 0, done = 0;
		double sum = 0;
		sums[0] = 0;
		float gain = 0;
		inPieces(filter, piece, [&](size_t filtered)
		{
			for (; measured < blocks && (measured + 1) * kBlock + kDelay <= filtered; ++measured)
			{
				sum += static_cast<double>(PowerOfBlock(&signal[measured * kBlock]));
				sums[measured + 1] = sum;
			}
			for (; done < blocks && (measured == blocks || done + 1 + kReachBlocks <= measured); ++done)
			{
				if (done == 0)
					gain = GainBefore(0, blocks);
				const float next = GainBefore(done + 1, blocks);
				ApplyBlock(&signal[done * kBlock], gain, next);
				gain = next;
			}
		});
	};
	shift();
	filter.Process(all);
	std::copy(all.begin(), all.end(), expected.Data());
	normalizer.Process(expected.Span().subspan(kDelay, kSamples));
	const auto check = [&](const char* name)
	{
		float worst = 0;
		for (size_t i = 0; i < kSamples - 16; ++i)
			worst = std::max(worst, std::abs(signal[i] - expected[kDelay + i]));
		std::printf("%s: differs by %.4f at most\n", name, static_cast<double>(worst));
	};
	NormalizeInBlocks(signal.data(), kSamples);
	check("blocks");

	harness::Compare("the parts, for each sample", {
		{"shift", shift},
		{"filter, 33 taps", [&] { filter.Process(all); }},
		{"25 taps", [&] { filter25.Process(all); }},
		{"21 taps", [&] { filter21.Process(all); }},
		{"normalizer now", [&] { normalizer.Process(signal); }},
		{"normalizer in blocks", [&] { NormalizeInBlocks(signal.data(), kSamples); }},
	}, kSamples, 20);
	harness::Compare("all, for each sample", {
		{"now", [&] { shift(); filter.Process(all); normalizer.Process(signal); }},
		{"shift and filter in pieces of 480", [&] { inPieces(filter, 480, nothing); normalizer.Process(signal); }},
		{"and the normalizer in blocks", [&] { inPieces(filter, 480, nothing); NormalizeInBlocks(signal.data(), kSamples); }},
		{"all in one pass, pieces of 464", [&] { onePass(filter, 464); }},
		{"pieces of 928", [&] { onePass(filter, 928); }},
		{"pieces of 464, 25 taps", [&] { onePass(filter25, 464); }},
		{"pieces of 464, 21 taps", [&] { onePass(filter21, 464); }},
	}, kSamples, 20);
}
