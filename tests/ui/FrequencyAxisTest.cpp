// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/Test.hpp"
#include "ui/FrequencyAxis.hpp"

#include <vector>

namespace ui
{

constexpr gpu::SpectrumRange kSpan{.centerFrequency = 98e6, .sampleRate = 8e6};

static std::vector<std::string> Labels(const FrequencyAxis& axis, float minSpacing)
{
	std::vector<std::string> labels;
	for (const FrequencyTick& tick : axis.Ticks(minSpacing))
		labels.push_back(tick.label);
	return labels;
}

TEST(AxisMapsBothWays)
{
	const FrequencyAxis axis({94e6, 102e6}, 100, 800);
	CHECK_NEAR(axis.PositionOf(94e6), 100, 1e-3);
	CHECK_NEAR(axis.PositionOf(98.7e6), 570, 1e-3);
	CHECK_NEAR(axis.FrequencyAt(570), 98.7e6, 10);
}

TEST(TicksAreRoundAndFarEnoughApart)
{
	const std::vector<std::string> wide{"94.0", "95.0", "96.0", "97.0", "98.0", "99.0", "100.0", "101.0", "102.0"};
	CHECK(Labels({{94e6, 102e6}, 0, 1000}, 80) == wide);
	const std::vector<std::string> quarters{"10489.25", "10489.50", "10489.75"};
	CHECK(Labels({{10489.1e6, 10489.9e6}, 0, 400}, 80) == quarters);
	const std::vector<std::string> fine{"97.975", "98.000", "98.025"};
	CHECK(Labels({{97.96e6, 98.04e6}, 0, 400}, 80) == fine);
	for (const double width : {48e3, 1e6, 3e6, 20e6, 61e6})
	{
		const FrequencyAxis axis({1e9, 1e9 + width}, 0, 1200);
		const std::vector<FrequencyTick> ticks = axis.Ticks(80);
		CHECK(ticks.size() >= 4);
		CHECK(axis.PositionOf(ticks[1].frequency) - axis.PositionOf(ticks[0].frequency) >= 80);
	}
}

TEST(DraggedFrequenciesAreRound)
{
	CHECK_EQUAL(RoundForDragging(99'123'456.7, 20e6 / 1000), 99'123'000.0);
	CHECK_EQUAL(RoundForDragging(99'123'456.7, 999), 99'123'500.0);
	CHECK_EQUAL(RoundForDragging(99'123'456.7, 50), 99'123'460.0);
	CHECK_EQUAL(RoundForDragging(-25'123'456.7, 0.5), -25'123'457.0);
}

TEST(ZoomKeepsTheFrequencyUnderTheMouse)
{
	FrequencyZoom zoom;
	const double mouse = 99.5e6;
	for (int notch = 0; notch < 5; ++notch)
	{
		const FrequencyAxis before(zoom.Visible(kSpan), 0, 1000);
		zoom.Magnify(1.25, mouse, kSpan);
		const FrequencyAxis after(zoom.Visible(kSpan), 0, 1000);
		CHECK_NEAR(after.Range().Width(), before.Range().Width() / 1.25, 1);
		CHECK_NEAR(after.PositionOf(mouse), before.PositionOf(mouse), 0.01);
	}
}

TEST(ZoomStaysInsideTheSpan)
{
	FrequencyZoom zoom;
	zoom.Magnify(4, 94.1e6, kSpan);
	zoom.Magnify(0.5, 101e6, kSpan); // around the far side, which would reach over the lower edge
	CHECK(zoom.Visible(kSpan).lowest >= 94e6);
	CHECK_NEAR(zoom.Visible(kSpan).Width(), 4e6, 1);
	zoom.Magnify(0.01, 98e6, kSpan);
	CHECK_NEAR(zoom.Visible(kSpan).lowest, 94e6, 1);
	CHECK_NEAR(zoom.Visible(kSpan).highest, 102e6, 1);
	zoom.Magnify(1e6, 98e6, kSpan);
	CHECK_NEAR(zoom.Visible(kSpan).Width(), FrequencyZoom::kMinWidth, 1);
}

TEST(VisiblePartMovesWithinTheSpan)
{
	FrequencyZoom zoom;
	zoom.Magnify(4, 98e6, kSpan);
	const auto checkRange = [&zoom](double lowest)
	{
		CHECK_NEAR(zoom.Visible(kSpan).lowest, lowest, 1);
		CHECK_NEAR(zoom.Visible(kSpan).Width(), 2e6, 1);
	};
	zoom.MoveTo(95.5e6, kSpan);
	checkRange(95.5e6);
	zoom.MoveTo(90e6, kSpan);
	checkRange(94e6);
	zoom.MoveTo(101e6, kSpan);
	checkRange(100e6);
	// The whole span has nowhere to go, also where its ends are no round numbers
	constexpr gpu::SpectrumRange kOdd{.centerFrequency = 10'489'550'000.1, .sampleRate = 8e6 / 3};
	FrequencyZoom whole;
	const modules::FrequencyRange before = whole.Visible(kOdd);
	whole.MoveTo(0, kOdd);
	CHECK_EQUAL(whole.Visible(kOdd).lowest, before.lowest);
	whole.MoveTo(20e9, kOdd);
	CHECK_EQUAL(whole.Visible(kOdd).highest, before.highest);
}

TEST(VisiblePartMovesJustFarEnoughToShowABand)
{
	FrequencyZoom zoom;
	const auto checkShow = [&zoom](double center, double halfWidth, double expectedLowest)
	{
		zoom.Show({.center = center, .lowEdge = -halfWidth, .highEdge = halfWidth}, kSpan);
		CHECK_NEAR(zoom.Visible(kSpan).lowest, expectedLowest, 1);
	};
	// There is nothing to do without a zoom
	checkShow(101.9e6, 100e3, 94e6);
	zoom.Magnify(4, 98e6, kSpan);
	checkShow(98.5e6, 100e3, 97e6);
	checkShow(99.5e6, 100e3, 97.6e6);
	checkShow(95e6, 100e3, 94.9e6);
	checkShow(101.9e6, 100e3, 100e6);
	// Wider than the visible part: only the centre
	checkShow(100.1e6, 1.5e6, 100e6);
	checkShow(97e6, 1.5e6, 97e6);
	CHECK_NEAR(zoom.Visible(kSpan).Width(), 2e6, 1);
}

TEST(ZoomMovesAlongWithARetune)
{
	FrequencyZoom zoom;
	zoom.Magnify(4, 99e6, kSpan);
	const modules::FrequencyRange before = zoom.Visible(kSpan);
	gpu::SpectrumRange span = kSpan;
	span.centerFrequency += 5e6;
	CHECK_NEAR(zoom.Visible(span).lowest, before.lowest + 5e6, 1);
	CHECK_NEAR(zoom.Visible(span).highest, before.highest + 5e6, 1);
}

TEST(ZoomFitsIntoANarrowerSpan)
{
	FrequencyZoom zoom;
	zoom.Magnify(2, 102e6, kSpan); // the upper half
	constexpr gpu::SpectrumRange kNarrow{.centerFrequency = 98e6, .sampleRate = 2e6};
	CHECK_NEAR(zoom.Visible(kNarrow).lowest, 97e6, 1);
	CHECK_NEAR(zoom.Visible(kNarrow).highest, 99e6, 1);
	// The whole span stays the whole span when it gets wider
	FrequencyZoom whole;
	whole.Magnify(1, 98e6, kNarrow);
	CHECK_NEAR(whole.Visible(kSpan).Width(), 8e6, 1);
}

} // namespace ui
