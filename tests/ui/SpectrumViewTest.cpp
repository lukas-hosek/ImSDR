// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/LiveSpectrum.hpp"
#include "ui/SpectrumView.hpp"
#include "ui/WaterfallPalette.hpp"

#include <algorithm>
#include <cmath>
#include <imgui_bevel/ThemeRegistry.hpp>
#include <string_view>
#include <vector>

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

TEST(CenterLineIsShownWhereTheCenterIsInView)
{
	constexpr ImU32 kColor = IM_COL32(1, 2, 3, 255);
	const ImRect area(100, 50, 900, 250);
	modules::FrequencyRange visible;
	test::ImGuiTester gui([&]
	{
		const FrequencyAxis axis(visible, area.Min.x, area.GetWidth());
		DrawCenterLine(ImGui::GetWindowDrawList(), area, axis, kRange, kColor);
	});
	const auto lineFor = [&](const modules::FrequencyRange& range)
	{
		visible = range;
		gui.Frame();
		return test::ImGuiTester::Extent(kColor);
	};
	// Also when it isn't in the middle
	for (const auto& [range, x] : {std::pair(modules::FrequencyRange{99e6, 101e6}, 500.0f),
			 std::pair(modules::FrequencyRange{99.9e6, 100.3e6}, 300.0f)})
	{
		const ImRect line = lineFor(range);
		CHECK_NEAR(line.Min.x, x, 1);
		CHECK_NEAR(line.GetWidth(), 1, 0.01);
		CHECK_EQUAL(line.Min.y, area.Min.y);
		// Dashed, so it may end a little above
		CHECK(line.Max.y > area.Max.y - 10 && line.Max.y <= area.Max.y);
	}
	// Nothing at all, with the centre on either side
	CHECK(lineFor({100.1e6, 100.5e6}).Min.x == FLT_MAX);
	CHECK(lineFor({99.1e6, 99.5e6}).Min.x == FLT_MAX);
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

TEST(PalettesOfThemesMatchThem)
{
	for (const char* const name : {"Navy", "Crimson", "hax0r"})
	{
		const auto palette = std::ranges::find(WaterfallPalettes(), std::string_view(name), &WaterfallPalette::name);
		CHECK(palette != WaterfallPalettes().end());
		if (palette == WaterfallPalettes().end())
			continue;
		// As dark as the spectrum above the waterfall
		CHECK_EQUAL(palette->stops.front(), bevel::FindTheme(name)->palette.wellFill);
		// hax0r has the yellow and the darker red of Classic
		if (palette->name == std::string_view("hax0r"))
			continue;
		std::vector<float> luminances;
		for (const uint32_t color : palette->Colors())
		{
			const ImVec4 rgb = ImGui::ColorConvertU32ToFloat4(color);
			luminances.push_back(0.2126f * rgb.x + 0.7152f * rgb.y + 0.0722f * rgb.z);
		}
		CHECK(std::ranges::is_sorted(luminances));
	}
}

} // namespace ui
