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
	explicit SpectrumTester(int size = kSize) : analyzer(device, {.size = size, .lineRate = 100}) {}

	// Feeds a tone that begins at phase 0, at a frequency given in bins from the centre
	void Feed(size_t count, int bin, const SpectrumRange& range)
	{
		const int size = analyzer.Settings().size;
		std::vector<std::complex<float>> samples(count);
		for (size_t index = 0; index < count; ++index)
		{
			const double turns = static_cast<double>(index % static_cast<size_t>(size)) * bin / size;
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

	// How much of a line is outside of this tone. The window makes its peak this wide.
	static double PowerBeside(const SpectrumLine& line, int bin, int peakHalfWidth = 4)
	{
		const int size = static_cast<int>(line.power.size());
		double power = 0;
		for (int index = 0; index < size; ++index)
		{
			if (std::abs(index - size / 2 - bin) > peakHalfWidth)
				power += line.power[static_cast<size_t>(index)];
		}
		return power;
	}

	static float PowerAt(const SpectrumLine& line, int bin)
	{
		return line.power[line.power.size() / 2 + static_cast<size_t>(bin)];
	}

	Instance instance{{}, true};
	Device device{instance};
	SpectrumAnalyzer analyzer;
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

// Longer than the stretches between the retunes of a drag
constexpr int kLongSize = 4096;
constexpr size_t kShortStretch = 3000;

TEST(ADragWithoutAnyWholeTransformStillGivesLines)
{
	SpectrumTester tester(kLongSize);
	// Each stretch has a frequency and a tone of its own
	constexpr int kStretches = 21;
	const auto toneOf = [](int stretch) { return 100 + 20 * stretch; };
	for (int stretch = 0; stretch < kStretches; ++stretch)
		tester.Feed(kShortStretch, toneOf(stretch), {.centerFrequency = 100e6 + stretch, .sampleRate = kRate});
	tester.WaitForLines(6);
	CHECK_EQUAL(tester.lines.size(), 6u);
	for (size_t index = 0; index < tester.lines.size(); ++index)
	{
		const SpectrumLine& line = tester.lines[index];
		CHECK_EQUAL(line.power.size(), size_t{kLongSize});
		// The last one that was over before the line's end. Where both end together, it isn't known to be over yet.
		const int stretch = static_cast<int>(((index + 1) * kLineSamples - 1) / kShortStretch) - 1;
		CHECK_EQUAL(line.range.centerFrequency, 100e6 + stretch);
		CHECK_NEAR(SpectrumTester::PowerAt(line, toneOf(stretch)), 1, 1e-5);
		// The peak is wider by as much as the stretch is shorter
		CHECK(SpectrumTester::PowerBeside(line, toneOf(stretch), 6) < 1e-7);
	}
}

TEST(AWholeTransformReplacesAShortOne)
{
	SpectrumTester tester(kLongSize);
	tester.Feed(kShortStretch, 500, kLow);
	tester.analyzer.MarkGap();
	// Too few for anything, so the short one is already in the sum when the whole one comes
	tester.Feed(1000, -300, kLow);
	tester.analyzer.MarkGap();
	tester.Feed(kLineSamples - kShortStretch - 1000, -300, kLow);
	tester.WaitForLines(1);
	CHECK_EQUAL(tester.lines.size(), 1u);
	CHECK(SpectrumTester::PowerBeside(tester.lines[0], -300) < kNothing);
	CHECK_NEAR(SpectrumTester::PowerAt(tester.lines[0], -300), 1, 1e-5);
}

TEST(AShortStretchAddsNothingToWholeTransforms)
{
	SpectrumTester tester(kLongSize);
	tester.Feed(6000, -300, kLow);
	tester.analyzer.MarkGap();
	tester.Feed(kShortStretch, 500, kLow);
	tester.analyzer.MarkGap();
	tester.Feed(kLineSamples - 6000 - kShortStretch, 500, kLow);
	tester.WaitForLines(1);
	CHECK_EQUAL(tester.lines.size(), 1u);
	CHECK(SpectrumTester::PowerBeside(tester.lines[0], -300) < kNothing);
	CHECK_NEAR(SpectrumTester::PowerAt(tester.lines[0], -300), 1, 1e-5);
}

TEST(AShortStretchAfterARetuneReplacesWholeTransforms)
{
	SpectrumTester tester(kLongSize);
	tester.Feed(6000, -300, kLow);
	tester.Feed(kShortStretch, 500, kHigh);
	constexpr SpectrumRange kThird{.centerFrequency = 300e6, .sampleRate = kRate};
	tester.Feed(kLineSamples - 6000 - kShortStretch, 0, kThird);
	tester.WaitForLines(1);
	CHECK_EQUAL(tester.lines.size(), 1u);
	CHECK(tester.lines[0].range == kHigh);
	CHECK_NEAR(SpectrumTester::PowerAt(tester.lines[0], 500), 1, 1e-5);
	CHECK(SpectrumTester::PowerBeside(tester.lines[0], 500, 6) < 1e-7);
}

TEST(AStretchOfAFewSamplesGivesNoLine)
{
	SpectrumTester tester(kLongSize);
	for (int stretch = 0; stretch < 50; ++stretch)
		tester.Feed(SpectrumAnalyzer::kMinSize - 1, 100, stretch % 2 == 0 ? kLow : kHigh);
	tester.device.WaitIdle();
	tester.ReadLines();
	CHECK_EQUAL(tester.lines.size(), 0u);
}

TEST(AShortStretchIsForgottenAtANewSampleRate)
{
	SpectrumTester tester(kLongSize);
	tester.Feed(kShortStretch, 100, kLow);
	// Until the first line's end at the new rate, too few for anything that could replace the old stretch
	constexpr SpectrumRange kFast{.centerFrequency = 100e6, .sampleRate = 2 * kRate};
	for (size_t fed = 0; fed <= 2 * kLineSamples; fed += SpectrumAnalyzer::kMinSize - 1)
	{
		tester.Feed(SpectrumAnalyzer::kMinSize - 1, 100, kFast);
		tester.analyzer.MarkGap();
	}
	tester.Feed(4 * kLineSamples, -300, kFast);
	tester.WaitForLines(2);
	CHECK_EQUAL(tester.lines.size(), 2u);
	CHECK(tester.lines[0].range == kFast);
	CHECK(SpectrumTester::PowerBeside(tester.lines[0], -300) < kNothing);
}

TEST(NothingFromBeforeANewRunGoesIntoALine)
{
	SpectrumTester tester(kLongSize);
	// Whole transforms of one range and a short stretch of another, in a line that isn't over yet
	tester.Feed(6000, 100, kLow);
	tester.Feed(kShortStretch, 500, kHigh);
	tester.analyzer.MarkNewRun();
	// Its first line ends before there is a transform
	tester.Feed(2 * kLineSamples, -300, kLow);
	tester.WaitForLines(1);
	CHECK_EQUAL(tester.lines.size(), 1u);
	CHECK(tester.lines[0].range == kLow);
	CHECK(SpectrumTester::PowerBeside(tester.lines[0], -300) < kNothing);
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
