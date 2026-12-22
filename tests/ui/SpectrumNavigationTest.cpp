// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/SpectrumNavigation.hpp"

#include <cmath>
#include <optional>

namespace ui
{

// A view with a button in it, over a span that follows the right button as the SDR does
struct SpectrumNavigationTester
{
	static constexpr ImRect kArea{100, 100, 900, 600};
	static constexpr float kScrollBarTop = 300;

	double FrequencyAt(float x) const
	{
		return FrequencyAxis(navigation.Visible(span), kArea.Min.x, kArea.GetWidth()).FrequencyAt(x);
	}
	// In the middle of the thumb. The thumb lies inside the scroll bar, a little shorter than it.
	ImVec2 Thumb() const
	{
		const modules::FrequencyRange visible = navigation.Visible(span);
		const double middle = (visible.lowest + visible.highest) / 2;
		const FrequencyAxis wholeSpan(FrequencyZoom().Visible(span), kArea.Min.x, kArea.GetWidth());
		return {wholeSpan.PositionOf(middle), kScrollBarTop + bevel::ScrollBar::Thickness() / 2};
	}

	gpu::SpectrumRange span{.centerFrequency = 100e6, .sampleRate = 8e6};
	std::optional<SpanGrid> grid;
	bool isLocked = false;
	int retunes = 0;
	int clicks = 0;
	bool isButtonHeld = false;
	SpectrumNavigation navigation;
	test::ImGuiTester gui{[this]
	{
		if (const std::optional<double> center = navigation.HandleMouse(kArea, span, grid))
		{
			++retunes;
			if (!isLocked)
				span.centerFrequency = *center;
		}
		ImGui::SetCursorScreenPos({kArea.Min.x, kScrollBarTop});
		navigation.RenderScrollBar(kArea.GetWidth(), span);
		ImGui::SetCursorScreenPos({kArea.Min.x, 400});
		if (ImGui::InvisibleButton("button", ImVec2(50, 50)))
			++clicks;
		isButtonHeld = ImGui::IsItemActive();
	}};
};

constexpr double kTolerance = 10; // Hz, far less than a pixel

// Zooms with the wheel in the middle, which is 1.25 for each notch
static void ZoomInWithWheel(SpectrumNavigationTester& tester)
{
	tester.gui.MoveTo({500, 200});
	tester.gui.Wheel(9);
	CHECK_NEAR(tester.navigation.Visible(tester.span).Width(), 8e6 / std::pow(1.25, 9), 1);
}

TEST(MiddleButtonMovesThePictureWithTheMouse)
{
	SpectrumNavigationTester tester;
	ZoomInWithWheel(tester);
	const double width = tester.navigation.Visible(tester.span).Width();
	// In the spectrum, on the scroll bar, on something that the left button clicks, and in the waterfall
	for (const ImVec2 start : {ImVec2(300, 150), ImVec2(300, 306), ImVec2(120, 420), ImVec2(700, 590)})
	{
		tester.gui.MoveTo(start);
		const double grabbed = tester.FrequencyAt(start.x);
		tester.gui.Press(ImGuiMouseButton_Middle);
		CHECK_NEAR(tester.FrequencyAt(start.x), grabbed, kTolerance);
		for (const float x : {start.x + 40, start.x + 41, start.x - 15})
		{
			tester.gui.MoveTo({x, 200});
			CHECK_NEAR(tester.FrequencyAt(x), grabbed, kTolerance);
		}
		tester.gui.Release(ImGuiMouseButton_Middle);
		const double afterwards = tester.FrequencyAt(500);
		tester.gui.MoveTo({500, 200});
		CHECK_EQUAL(tester.FrequencyAt(500), afterwards);
	}
	CHECK_NEAR(tester.navigation.Visible(tester.span).Width(), width, 1);
	CHECK_EQUAL(tester.retunes, 0);
	CHECK_EQUAL(tester.clicks, 0);
}

TEST(MovedPictureWaitsForTheMouseAtTheEndsOfTheSpan)
{
	SpectrumNavigationTester tester;
	ZoomInWithWheel(tester);
	tester.gui.MoveTo({500, 200});
	const double grabbed = tester.FrequencyAt(500);
	tester.gui.Press(ImGuiMouseButton_Middle);
	// Far out of the area and the window. The visible part is about a seventh of the span.
	tester.gui.MoveTo({5000, 200});
	CHECK_NEAR(tester.navigation.Visible(tester.span).lowest, 96e6, 1);
	tester.gui.MoveTo({4500, 200});
	CHECK_NEAR(tester.navigation.Visible(tester.span).lowest, 96e6, 1);
	tester.gui.MoveTo({520, 200});
	CHECK_NEAR(tester.FrequencyAt(520), grabbed, kTolerance);
	tester.gui.MoveTo({-4000, 200});
	CHECK_NEAR(tester.navigation.Visible(tester.span).highest, 104e6, 1);
	tester.gui.Release(ImGuiMouseButton_Middle);
	CHECK_EQUAL(tester.retunes, 0);
}

TEST(WholeSpanCannotBeMoved)
{
	SpectrumNavigationTester tester;
	for (const ImVec2 start : {ImVec2(500, 200), tester.Thumb()})
	{
		for (const ImGuiMouseButton button : {ImGuiMouseButton_Middle, ImGuiMouseButton_Left})
		{
			tester.gui.MoveTo(start);
			tester.gui.Press(button);
			tester.gui.MoveTo(start + ImVec2(100, 0));
			tester.gui.Release(button);
			CHECK_EQUAL(tester.navigation.Visible(tester.span).lowest, 96e6);
			CHECK_EQUAL(tester.navigation.Visible(tester.span).highest, 104e6);
		}
	}
	// The thumb fills the bar, up to its ends
	const ImU32 thumb = test::ImGuiTester::ColorAt({500, 306});
	CHECK(thumb != bevel::GetStyle().colors.wellFill);
	CHECK_EQUAL(test::ImGuiTester::ColorAt({106, 306}), thumb);
	CHECK_EQUAL(test::ImGuiTester::ColorAt({894, 306}), thumb);
	ZoomInWithWheel(tester);
	CHECK_EQUAL(test::ImGuiTester::ColorAt({106, 306}), bevel::GetStyle().colors.wellFill);
	CHECK_EQUAL(test::ImGuiTester::ColorAt({894, 306}), bevel::GetStyle().colors.wellFill);
}

TEST(ScrollBarMovesTheVisiblePart)
{
	SpectrumNavigationTester tester;
	ZoomInWithWheel(tester);
	const double width = tester.navigation.Visible(tester.span).Width();
	tester.gui.MoveTo(tester.Thumb());
	tester.gui.Press();
	tester.gui.MoveTo(tester.Thumb() + ImVec2(100, 0));
	// An eighth of the bar is an eighth of the span, but for the insets of 2 px, each 10 kHz wide
	constexpr double kInset = 20e3;
	CHECK_NEAR(tester.FrequencyAt(500), 101e6, kInset);
	tester.gui.MoveTo({2000, 306});
	CHECK_NEAR(tester.navigation.Visible(tester.span).highest, 104e6, 1);
	tester.gui.Release();
	// A click beside the thumb
	tester.gui.Click({300, 306});
	CHECK_NEAR(tester.FrequencyAt(500), 98e6, kInset);
	tester.gui.Click({101, 306});
	CHECK_NEAR(tester.navigation.Visible(tester.span).lowest, 96e6, 1);
	CHECK_NEAR(tester.navigation.Visible(tester.span).Width(), width, 1);
	CHECK_EQUAL(tester.retunes, 0);
	// The wheel zooms there, too
	tester.gui.MoveTo({300, 306});
	const double underMouse = tester.FrequencyAt(300);
	tester.gui.Wheel(1);
	CHECK_NEAR(tester.navigation.Visible(tester.span).Width(), width / 1.25, 1);
	CHECK_NEAR(tester.FrequencyAt(300), underMouse, kTolerance);
}

TEST(RightButtonTunesAndKeepsTheVisiblePart)
{
	SpectrumNavigationTester tester;
	ZoomInWithWheel(tester);
	tester.gui.MoveTo({500, 200});
	const double grabbed = tester.FrequencyAt(500);
	const double offset = tester.navigation.Visible(tester.span).lowest - tester.span.centerFrequency;
	tester.gui.Press(ImGuiMouseButton_Right);
	CHECK_EQUAL(tester.retunes, 0);
	tester.gui.MoveTo({600, 200});
	CHECK_EQUAL(tester.retunes, 1);
	CHECK(tester.span.centerFrequency < 100e6);
	// The centre is rounded to 1 kHz, about half a pixel
	CHECK_NEAR(tester.FrequencyAt(600), grabbed, 1000);
	CHECK_NEAR(tester.navigation.Visible(tester.span).lowest - tester.span.centerFrequency, offset, 1);
	// Zooming meanwhile works
	const double width = tester.navigation.Visible(tester.span).Width();
	tester.gui.Wheel(1);
	CHECK_NEAR(tester.navigation.Visible(tester.span).Width(), width / 1.25, 1);
	tester.gui.Release(ImGuiMouseButton_Right);
	tester.gui.MoveTo({400, 200});
	CHECK_EQUAL(tester.retunes, 1);
}

// The SDR at 100.625 MHz, with a radio at 102.8 MHz on a grid of 100 kHz
TEST(SpanGridLandsTheBandOnItsSteps)
{
	const SpanGrid grid{.offset = 2.175e6, .step = 100e3, .centers = {1e6, 6e9}};
	CHECK_EQUAL(grid.Nearest(100.625e6).value(), 100.625e6);
	CHECK_EQUAL(grid.Nearest(100.674e6).value(), 100.625e6);
	CHECK_EQUAL(grid.Nearest(100.676e6).value(), 100.725e6);
	CHECK_EQUAL(grid.Nearest(100.8e6).value(), 100.825e6);
	CHECK_EQUAL(grid.Nearest(100.5e6).value(), 100.525e6);
	CHECK_EQUAL(grid.Nearest(105e6).value(), 105.025e6);

	// A radio that is off its grid comes onto it
	const SpanGrid off{.offset = 2.212e6, .step = 100e3, .centers = {1e6, 6e9}};
	CHECK_EQUAL(off.Nearest(100.625e6).value(), 100.588e6);
	CHECK_EQUAL(off.Nearest(100.7e6).value(), 100.688e6);

	// Left of the centre, and below 0 Hz
	const SpanGrid left{.offset = -3.9e6, .step = 25e3, .centers = {1e6, 6e9}};
	CHECK_EQUAL(left.Nearest(2.51e6).value(), 2.5e6);
}

TEST(SpanGridEndsWithTheLastStepInTheRange)
{
	const SpanGrid grid{.offset = 2.175e6, .step = 100e3, .centers = {96e6, 101e6}};
	CHECK_EQUAL(grid.Nearest(100.99e6).value(), 100.925e6);
	CHECK_EQUAL(grid.Nearest(200e6).value(), 100.925e6);
	CHECK_EQUAL(grid.Nearest(96.01e6).value(), 96.025e6);
	CHECK_EQUAL(grid.Nearest(-5e6).value(), 96.025e6);
	// Both ends may be steps themselves
	const SpanGrid exact{.offset = 2e6, .step = 100e3, .centers = {96e6, 101e6}};
	CHECK_EQUAL(exact.Nearest(200e6).value(), 101e6);
	CHECK_EQUAL(exact.Nearest(0).value(), 96e6);
	// A locked SDR has only one centre
	const SpanGrid locked{.offset = 2.212e6, .step = 100e3, .centers = {100.625e6, 100.625e6}};
	CHECK(!locked.Nearest(100.625e6));
	const SpanGrid between{.offset = 0, .step = 100e3, .centers = {100.61e6, 100.69e6}};
	CHECK(!between.Nearest(100.65e6));
}

// A pixel is 10 kHz wide
TEST(RightButtonDragsInTheStepsOfTheGrid)
{
	SpectrumNavigationTester tester;
	tester.span.centerFrequency = 100.625e6;
	tester.grid = SpanGrid{.offset = 2.175e6, .step = 100e3, .centers = {1e6, 6e9}};
	tester.gui.MoveTo({500, 200});
	tester.gui.Press(ImGuiMouseButton_Right);
	// Not a drag yet
	tester.gui.MoveTo({495, 200});
	tester.gui.MoveTo({505, 200});
	CHECK_EQUAL(tester.retunes, 0);
	tester.gui.MoveTo({493, 200});
	CHECK_EQUAL(tester.span.centerFrequency, 100.725e6);
	tester.gui.MoveTo({486, 200});
	CHECK_EQUAL(tester.span.centerFrequency, 100.725e6);
	tester.gui.MoveTo({484, 200});
	CHECK_EQUAL(tester.span.centerFrequency, 100.825e6);
	// Back to where it began, and on to the other side
	tester.gui.MoveTo({500, 200});
	CHECK_EQUAL(tester.span.centerFrequency, 100.625e6);
	tester.gui.MoveTo({520, 200});
	CHECK_EQUAL(tester.span.centerFrequency, 100.425e6);
	tester.gui.Release(ImGuiMouseButton_Right);

	// The next one has to go that far again
	const int retunes = tester.retunes;
	tester.gui.Press(ImGuiMouseButton_Right);
	tester.gui.MoveTo({515, 200});
	CHECK_EQUAL(tester.retunes, retunes);
	tester.gui.MoveTo({510, 200});
	CHECK_EQUAL(tester.span.centerFrequency, 100.525e6);
	tester.gui.Release(ImGuiMouseButton_Right);
}

TEST(RightButtonDragsFromTheFirstPixelWithoutAGrid)
{
	SpectrumNavigationTester tester;
	tester.gui.MoveTo({500, 200});
	tester.gui.Press(ImGuiMouseButton_Right);
	tester.gui.MoveTo({499, 200});
	CHECK_EQUAL(tester.span.centerFrequency, 100.01e6);
	tester.gui.Release(ImGuiMouseButton_Right);
}

TEST(WheelRestsWhileTheMiddleButtonIsDown)
{
	SpectrumNavigationTester tester;
	ZoomInWithWheel(tester);
	const double width = tester.navigation.Visible(tester.span).Width();
	tester.gui.Press(ImGuiMouseButton_Middle);
	tester.gui.Wheel(1);
	tester.gui.Wheel(-2);
	CHECK_EQUAL(tester.navigation.Visible(tester.span).Width(), width);
	tester.gui.Release(ImGuiMouseButton_Middle);
	tester.gui.Wheel(1);
	CHECK_NEAR(tester.navigation.Visible(tester.span).Width(), width / 1.25, 1);
}

TEST(OnlyOneButtonDragsAtATime)
{
	SpectrumNavigationTester tester;
	ZoomInWithWheel(tester);

	// The middle button drags: neither the right nor the left one does anything, also after it is up
	tester.gui.MoveTo({120, 420});
	tester.gui.Press(ImGuiMouseButton_Middle);
	tester.gui.Press(ImGuiMouseButton_Right);
	tester.gui.Press();
	tester.gui.MoveTo({125, 420});
	CHECK(!tester.isButtonHeld);
	tester.gui.Release(ImGuiMouseButton_Middle);
	double lowest = tester.navigation.Visible(tester.span).lowest;
	tester.gui.MoveTo({130, 420});
	tester.gui.Release(ImGuiMouseButton_Right);
	tester.gui.Release();
	CHECK_EQUAL(tester.retunes, 0);
	CHECK_EQUAL(tester.clicks, 0);
	CHECK_EQUAL(tester.navigation.Visible(tester.span).lowest, lowest);

	// The right button drags
	tester.isLocked = true;
	tester.gui.Press(ImGuiMouseButton_Right);
	tester.gui.Press(ImGuiMouseButton_Middle);
	tester.gui.Press();
	tester.gui.MoveTo({140, 420});
	CHECK(!tester.isButtonHeld);
	CHECK_EQUAL(tester.retunes, 1);
	CHECK_EQUAL(tester.navigation.Visible(tester.span).lowest, lowest);
	for (const ImGuiMouseButton button : {ImGuiMouseButton_Right, ImGuiMouseButton_Middle, ImGuiMouseButton_Left})
		tester.gui.Release(button);
	CHECK_EQUAL(tester.clicks, 0);

	// The left button holds something, first the button and then the thumb
	for (const ImVec2 start : {ImVec2(120, 420), tester.Thumb()})
	{
		tester.gui.MoveTo(start);
		tester.gui.Press();
		for (const ImGuiMouseButton button : {ImGuiMouseButton_Right, ImGuiMouseButton_Middle})
		{
			lowest = tester.navigation.Visible(tester.span).lowest;
			tester.gui.Press(button);
			// Only upwards, so that the thumb stays where it is
			tester.gui.MoveTo(start - ImVec2(0, 20));
			tester.gui.MoveTo(start);
			tester.gui.Release(button);
			CHECK_EQUAL(tester.navigation.Visible(tester.span).lowest, lowest);
		}
		tester.gui.Release();
	}
	CHECK_EQUAL(tester.retunes, 1);
	CHECK_EQUAL(tester.clicks, 1);

	// Afterwards, every button works again
	tester.gui.Click({120, 420});
	CHECK_EQUAL(tester.clicks, 2);
}

TEST(NothingMovesWithoutASpan)
{
	SpectrumNavigationTester tester;
	tester.span.sampleRate = 0;
	for (const ImGuiMouseButton button : {ImGuiMouseButton_Left, ImGuiMouseButton_Right, ImGuiMouseButton_Middle})
	{
		for (const float y : {200.0f, 306.0f})
		{
			tester.gui.MoveTo({500, y});
			tester.gui.Press(button);
			tester.gui.Wheel(1);
			tester.gui.MoveTo({600, y});
			tester.gui.Release(button);
		}
	}
	CHECK_EQUAL(tester.retunes, 0);
	tester.span.sampleRate = 8e6;
	CHECK_EQUAL(tester.navigation.Visible(tester.span).lowest, 96e6);
	CHECK_EQUAL(tester.navigation.Visible(tester.span).highest, 104e6);
}

} // namespace ui
