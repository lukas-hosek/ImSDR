// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/Test.hpp"
#include "ui/LiveSpectrum.hpp"
#include "ui/SpectrumView.hpp"
#include "ui/WaterfallPalette.hpp"

#include <algorithm>
#include <cmath>

namespace ui
{

constexpr gpu::SpectrumRange kRange{.centerFrequency = 100e6, .sampleRate = 2e6};
constexpr float kNoise = 1e-10f;

// One tone in one bin
static gpu::SpectrumLine LineWithTone(size_t size, size_t bin, float power)
{
	gpu::SpectrumLine line{.range = kRange, .power = std::vector<float>(size, kNoise)};
	line.power[bin] = power;
	return line;
}

TEST(TraceHasTheToneAtItsFrequencyAndLevel)
{
	const gpu::SpectrumLine line = LineWithTone(16384, 12'000, 0.01f);
	const double frequency = 99e6 + 2e6 * 12'000 / 16384;
	// Many bins for each pixel, about one, and many pixels for each bin
	for (const double width : {2e6, 120e3, 5e3})
	{
		const FrequencyAxis axis({frequency - 0.3003 * width, frequency + 0.6997 * width}, 50, 1000);
		std::vector<TracePoint> points;
		CalculateTrace(line, axis, 50, 1050, points);
		const auto peak = std::ranges::max_element(points, {}, &TracePoint::power);
		CHECK_EQUAL(peak->power, 0.01f);
		CHECK_NEAR(peak->x, axis.PositionOf(frequency), 1);
		CHECK(std::ranges::is_sorted(points, {}, &TracePoint::x));
		CHECK(std::ranges::count(points, 0.01f, &TracePoint::power) == 1);
	}
}

TEST(TraceCoversOnlyItsOwnRange)
{
	const gpu::SpectrumLine line = LineWithTone(1024, 10, 1);
	std::vector<TracePoint> points;
	// The source was already retuned by half of its span, but the line is still from before
	CalculateTrace(line, FrequencyAxis({100e6, 102e6}, 0, 1000), 0, 1000, points);
	CHECK_NEAR(points.front().x, 0.5, 1);
	CHECK_NEAR(points.back().x, 500, 2);
	// And downwards, with many bins for each pixel and with a few
	for (const float width : {100.0f, 1000.0f})
	{
		CalculateTrace(line, FrequencyAxis({98e6, 100e6}, 0, width), 0, width, points);
		CHECK_NEAR(points.front().x, width / 2, 2);
		CHECK_NEAR(points.back().x, width, 2);
		CalculateTrace(line, FrequencyAxis({90e6, 92e6}, 0, width), 0, width, points);
		CHECK(points.empty());
	}
	CalculateTrace(line, FrequencyAxis({200e6, 202e6}, 0, 1000), 0, 1000, points);
	CHECK(points.empty());
	CalculateTrace({}, FrequencyAxis({100e6, 102e6}, 0, 1000), 0, 1000, points);
	CHECK(points.empty());
}

TEST(AverageIsOverThePowerOfTheLastLines)
{
	SpectrumAverage average;
	average.SetDepth(2);
	average.Add(LineWithTone(16, 3, 4));
	CHECK_EQUAL(average.Result().power[3], 4);
	average.Add(LineWithTone(16, 3, 2));
	CHECK_EQUAL(average.Result().power[3], 3);
	average.Add(LineWithTone(16, 3, 1));
	CHECK_EQUAL(average.Result().power[3], 1.5f);
	average.SetDepth(1);
	CHECK_EQUAL(average.Result().power[3], 1);
	CHECK_EQUAL(average.Result().power[4], kNoise);
}

TEST(AverageNeverMixesRangesOrSizes)
{
	SpectrumAverage average;
	average.SetDepth(4);
	average.Add(LineWithTone(16, 3, 4));
	gpu::SpectrumLine retuned = LineWithTone(16, 3, 2);
	retuned.range.centerFrequency += 1e6;
	average.Add(retuned);
	CHECK_EQUAL(average.Result().power[3], 2);
	CHECK(average.Result().range == retuned.range);
	average.Add(LineWithTone(32, 3, 1));
	CHECK_EQUAL(average.Result().power.size(), 32u);
	CHECK_EQUAL(average.Result().power[3], 1);
}

TEST(LevelLimitsStayApartAndInWholeDb)
{
	SpectrumViewSettings settings;
	settings.SetMaxDb(-35.4f);
	CHECK_EQUAL(settings.maxDb, -35);
	settings.SetMaxDb(-200);
	CHECK_EQUAL(settings.maxDb, -100);
	settings.SetMaxDb(50);
	CHECK_EQUAL(settings.maxDb, 20);
	settings.SetMinDb(10);
	CHECK_EQUAL(settings.minDb, 0);
	settings.SetMinDb(-500);
	CHECK_EQUAL(settings.minDb, -160);
}

TEST(LevelsFromAFileStayInTheirRange)
{
	const auto levels = [](float min, float max)
	{
		ui::SpectrumViewSettings settings;
		settings.SetLevels(min, max);
		return std::pair(settings.minDb, settings.maxDb);
	};
	// Also where neither limit could be set alone, beside the default of the other
	CHECK((levels(-155, -115) == std::pair(-155.0f, -115.0f)));
	CHECK((levels(-10, 15) == std::pair(-10.0f, 15.0f)));
	CHECK((levels(-60.4f, -20.4f) == std::pair(-60.0f, -20.0f)));
	CHECK((levels(-20, -60) == std::pair(-80.0f, -60.0f)));
	CHECK((levels(1e30f, -1e30f) == std::pair(-160.0f, -140.0f)));
	CHECK((levels(-1e30f, 1e30f) == std::pair(-160.0f, 20.0f)));
}

TEST(PalettesRunThroughTheirStops)
{
	for (const WaterfallPalette& palette : WaterfallPalettes())
	{
		const std::array<uint32_t, 256> colors = palette.Colors();
		for (size_t stop = 0; stop < palette.stops.size(); ++stop)
			CHECK_EQUAL(colors[stop * 51], palette.stops[stop]);
	}
}

} // namespace ui
