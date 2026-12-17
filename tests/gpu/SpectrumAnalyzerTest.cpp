// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// What happens around retunes, gaps and a slow reader. tests/test_spectrum.py checks the values of the lines.

#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "gpu/SpectrumAnalyzer.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <thread>

namespace gpu
{

constexpr int kSize = 1024;
constexpr double kRate = 1'000'000;
constexpr size_t kLineSamples = 10'000; // at 100 lines per second

class SpectrumTester final
{
public:
	// Feeds a tone that begins at phase 0, at a frequency given in bins from the centre
	void Feed(size_t count, int bin, const SpectrumRange& range)
	{
		std::vector<std::complex<float>> samples(count);
		for (size_t index = 0; index < count; ++index)
		{
			const double turns = static_cast<double>(index % kSize) * bin / kSize;
			samples[index] = std::polar(1.0, 2 * std::numbers::pi * turns);
		}
		for (std::span<const std::complex<float>> rest = samples; !rest.empty();)
		{
			rest = rest.subspan(analyzer.Process(rest, range));
			ReadLines();
		}
	}

	// Waits for all lines until there are this many
	void WaitForLines(size_t count)
	{
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
		while (lines.size() < count && std::chrono::steady_clock::now() < deadline)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			ReadLines();
		}
	}

	void ReadLines()
	{
		for (SpectrumLine line; analyzer.ReadLine(line);)
			lines.push_back(line);
	}

	// How much of a line is outside of this tone
	static double PowerBeside(const SpectrumLine& line, int bin)
	{
		constexpr int kPeakHalfWidth = 4; // of the window
		double power = 0;
		for (int index = 0; index < kSize; ++index)
		{
			if (std::abs(index - kSize / 2 - bin) > kPeakHalfWidth)
				power += line.power[static_cast<size_t>(index)];
		}
		return power;
	}

	Instance instance{{}, true};
	Device device{instance};
	SpectrumAnalyzer analyzer{device, {.size = kSize, .lineRate = 100}};
	std::vector<SpectrumLine> lines;
};

constexpr double kNothing = 1e-8; // the window's sidelobes
constexpr SpectrumRange kLow{.centerFrequency = 100e6, .sampleRate = kRate};
constexpr SpectrumRange kHigh{.centerFrequency = 200e6, .sampleRate = kRate};

TEST(ARetuneNeverMixesTwoRanges)
{
	SpectrumTester tester;
	// In the middle of the second line, and of a transform
	tester.Feed(kLineSamples + 5123, 100, kLow);
	tester.Feed(2 * kLineSamples, -50, kHigh);
	tester.WaitForLines(3);
	CHECK_EQUAL(tester.lines.size(), 3u);
	CHECK(tester.lines[0].range == kLow);
	CHECK(SpectrumTester::PowerBeside(tester.lines[0], 100) < kNothing);
	for (const size_t index : {1u, 2u})
	{
		CHECK(tester.lines[index].range == kHigh);
		CHECK(SpectrumTester::PowerBeside(tester.lines[index], -50) < kNothing);
		CHECK_NEAR(tester.lines[index].power[kSize / 2 - 50], 1, 1e-5);
	}
}

TEST(ALineKeepsTheOldRangeIfTheNewOneHasNoTransformYet)
{
	SpectrumTester tester;
	tester.Feed(kLineSamples - 100, 100, kLow);
	tester.Feed(100, -50, kHigh);
	tester.WaitForLines(1);
	CHECK_EQUAL(tester.lines.size(), 1u);
	CHECK(tester.lines[0].range == kLow);
	CHECK(SpectrumTester::PowerBeside(tester.lines[0], 100) < kNothing);
}

TEST(NoTransformReachesOverAGap)
{
	SpectrumTester tester;
	// The tone starts again after the gap, so a transform over it would contain a jump of the phase
	tester.Feed(4567, 100, kLow);
	tester.analyzer.MarkGap();
	tester.Feed(kLineSamples - 4567, 100, kLow);
	tester.WaitForLines(1);
	CHECK_EQUAL(tester.lines.size(), 1u);
	CHECK(SpectrumTester::PowerBeside(tester.lines[0], 100) < kNothing);
	CHECK_NEAR(tester.lines[0].power[kSize / 2 + 100], 1, 1e-5);
}

TEST(ANewSampleRateStartsANewLine)
{
	SpectrumTester tester;
	tester.Feed(kLineSamples / 2, 100, kLow);
	constexpr SpectrumRange kFast{.centerFrequency = 100e6, .sampleRate = 2 * kRate};
	tester.Feed(2 * kLineSamples - 1, 100, kFast);
	CHECK_EQUAL(tester.lines.size(), 0u);
	tester.Feed(1, 100, kFast);
	tester.WaitForLines(1);
	CHECK_EQUAL(tester.lines.size(), 1u);
	CHECK(tester.lines[0].range == kFast);
}

TEST(TakesNothingWhileTooManyLinesWaitToBeRead)
{
	SpectrumTester tester;
	const std::vector<std::complex<float>> samples(1'000'000);
	size_t taken = 0;
	for (size_t count = 1; count != 0;)
	{
		count = tester.analyzer.Process(std::span(samples).subspan(taken), kLow);
		taken += count;
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	CHECK(taken > 0 && taken < samples.size());
	tester.WaitForLines(taken / kLineSamples);
	CHECK_EQUAL(tester.lines.size(), taken / kLineSamples);
	CHECK(tester.analyzer.Process(std::span(samples).subspan(taken), kLow) > 0);
}

TEST(CanBeDestroyedWhileTheGpuWorks)
{
	SpectrumTester tester;
	for (int round = 0; round < 10; ++round)
	{
		SpectrumAnalyzer analyzer(tester.device, {.size = 1 << 16, .lineRate = 100});
		const std::vector<std::complex<float>> samples(500'000);
		CHECK(analyzer.Process(samples, kLow) > 0);
	}
}

TEST(OnlyCertainSizesArePossible)
{
	SpectrumTester tester;
	for (const int size : {0, -1024, 1000, 512, 1 << 19})
	{
		bool isRefused = false;
		try
		{
			SpectrumAnalyzer(tester.device, {.size = size});
		}
		catch (const std::invalid_argument&)
		{
			isRefused = true;
		}
		CHECK(isRefused);
	}
}

} // namespace gpu
