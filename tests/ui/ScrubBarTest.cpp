// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/ScrubBar.hpp>
#include <imgui_bevel/Style.hpp>
#include <vector>

using test::ImGuiTester;

// The well's top left corner. Its track begins 4 px further in, and is 500 px long and 26 px high.
constexpr ImVec2 kWell(100, 100);
constexpr float kTrackLeft = 104;
constexpr float kTrackBottom = 128;
constexpr float kMiddle = 115;
constexpr double kLength = 10; // seconds

struct ScrubBarTester
{
	static float XOf(double seconds) { return kTrackLeft + static_cast<float>(seconds / kLength) * 500; }

	// What is drawn in exactly this colour, which ColorAt doesn't see where it is translucent
	static ImRect Extent(ImU32 color)
	{
		ImRect extent(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
		for (const ImDrawList* const list : ImGui::GetDrawData()->CmdLists)
		{
			for (const ImDrawVert& vertex : list->VtxBuffer)
			{
				if (vertex.col == color)
					extent.Add(vertex.pos);
			}
		}
		return extent;
	}

	bevel::ScrubBar bar{"scrub"};
	double position = 2;
	double length = kLength;
	std::vector<float> envelope;
	std::vector<double> markers;
	int changeCount = 0;
	ImGuiTester gui{[this]
	{
		ImGui::SetCursorScreenPos(kWell);
		ImGui::SetNextItemWidth(508);
		if (bar.Render(position, length, envelope, markers))
			++changeCount;
	}};
};

TEST(ScrubBarJumpsAndScrubs)
{
	ScrubBarTester tester;
	tester.gui.Click({ScrubBarTester::XOf(5), kMiddle});
	CHECK_EQUAL(tester.position, 5.0);
	CHECK_EQUAL(tester.changeCount, 1);
	tester.gui.MoveTo({ScrubBarTester::XOf(7), kMiddle});
	CHECK_EQUAL(tester.position, 5.0);

	// Also beside the bar, as far as its ends
	tester.gui.Press();
	tester.gui.MoveTo({ScrubBarTester::XOf(7), 300});
	CHECK_EQUAL(tester.position, 7.0);
	tester.gui.MoveTo({900, 300});
	CHECK_EQUAL(tester.position, kLength);
	tester.gui.MoveTo({0, 300});
	CHECK_EQUAL(tester.position, 0.0);
	tester.gui.Release();
	const int changeCount = tester.changeCount;
	tester.gui.MoveTo({ScrubBarTester::XOf(3), kMiddle});
	CHECK_EQUAL(tester.changeCount, changeCount);

	// Without a length there is nothing to move
	tester.length = 0;
	tester.gui.Click({ScrubBarTester::XOf(5), kMiddle});
	CHECK_EQUAL(tester.position, 0.0);
	CHECK_EQUAL(tester.changeCount, changeCount);
}

TEST(ScrubBarShowsWhatWasPlayed)
{
	ScrubBarTester tester;
	tester.position = 2.5;
	tester.markers.push_back(6);
	tester.envelope = {0.5f, 0.5f, 0.5f};
	tester.gui.MoveTo({900, 600});
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImRect played = ScrubBarTester::Extent(bevel::WithAlpha(colors.accent, bevel::kListSelectedAlpha));
	CHECK_NEAR(played.Max.x, ScrubBarTester::XOf(2.5), 1.0f);
	// The grab is centred on the position
	CHECK(ImGuiTester::ColorAt({ScrubBarTester::XOf(2.5), kMiddle}) == colors.accent);
	CHECK(ImGuiTester::ColorAt({ScrubBarTester::XOf(2.5) - 7, kMiddle}) != colors.accent);
	CHECK(ImGuiTester::ColorAt({ScrubBarTester::XOf(2.5) + 7, kMiddle}) != colors.accent);
	// A marker stands over the top edge
	CHECK(ImGuiTester::ColorAt({ScrubBarTester::XOf(6), kWell.y - 0.5f}) == colors.accentText);
	CHECK(ImGuiTester::ColorAt({ScrubBarTester::XOf(5), kWell.y - 0.5f}) != colors.accentText);
	// The envelope fills the lower half of the track, all along it
	const ImRect level = ScrubBarTester::Extent(bevel::WithAlpha(colors.accentTextHover, 0.22f));
	CHECK_NEAR(level.Min.x, kTrackLeft, 0.5f);
	CHECK_NEAR(level.Max.x, ScrubBarTester::XOf(kLength), 0.5f);
	CHECK_NEAR(level.Min.y, kMiddle, 0.5f);
	CHECK_NEAR(level.Max.y, kTrackBottom, 0.5f);

	// Over it, a line and a tag show the time under the mouse
	tester.gui.MoveTo({ScrubBarTester::XOf(4), kMiddle});
	CHECK(ImGuiTester::ColorAt({ScrubBarTester::XOf(4) + 0.5f, kMiddle}) == colors.text);
	const ImRect tag = ScrubBarTester::Extent(colors.popoverBg);
	CHECK_NEAR(tag.GetCenter().x, ScrubBarTester::XOf(4), 1.0f);
	CHECK_NEAR(tag.Max.y, kWell.y - 6, 0.5f);
}

TEST(ScrubBarWritesMinutesSecondsAndTenths)
{
	CHECK_EQUAL(bevel::ScrubBar::FormatTime(0), "00:00.0");
	CHECK_EQUAL(bevel::ScrubBar::FormatTime(-1), "00:00.0");
	CHECK_EQUAL(bevel::ScrubBar::FormatTime(83.44), "01:23.4");
	CHECK_EQUAL(bevel::ScrubBar::FormatTime(59.96), "01:00.0");
	CHECK_EQUAL(bevel::ScrubBar::FormatTime(4500), "75:00.0");
}
