// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/DisplayPopover.hpp"
#include "ui/WaterfallPalette.hpp"

#include <string>
#include <vector>

// The rows with a control, from the top
enum DisplayPopoverRow
{
	kBinsRow,
	kWindowRow,
	kAveragingRow,
	kLineRateRow,
	kPaletteRow,
	kSpeedRow,
	kFrameCapRow,
	kDisplayPopoverRowCount,
};

struct DisplayPopoverTester
{
	// The key in the top left corner, so the popover slides to the left edge of its area
	void Open()
	{
		gui.Click({20, 20});
		rows = gui.FindControls({140, 60}, {140, 690});
	}

	std::vector<ImVec2> Keys(DisplayPopoverRow row)
	{
		return gui.FindControls({120, rows[row].y}, {345, rows[row].y});
	}

	// Opens the list of the row and clicks one of its options
	void Pick(DisplayPopoverRow row, size_t option, size_t optionCount)
	{
		gui.Click(rows[row]);
		const std::vector<ImVec2> options = gui.FindControls({200, rows[row].y + 14}, {200, 690});
		CHECK_EQUAL(options.size(), optionCount);
		if (option < options.size())
			gui.Click(options[option]);
	}

	ui::DisplayPopover popover;
	ui::DisplaySettings settings;
	ui::DisplayFacts facts{.sampleRate = 8e6, .refreshRate = 60, .waterfallRows = 500};
	std::vector<ImVec2> rows;
	test::ImGuiTester gui{[this] { popover.Render(ImRect(8, 60, 992, 692), settings, facts); }};
};

TEST(DisplayPopoverSetsTheSpectrumAndTheWaterfall)
{
	DisplayPopoverTester tester;
	tester.Open();
	CHECK_EQUAL(tester.rows.size(), size_t(kDisplayPopoverRowCount));
	if (tester.rows.size() != kDisplayPopoverRowCount)
		return;
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("One row per line · ≈ 20 s on screen"));
	// The units after the keys
	CHECK(text.contains("Line rate /s"));
	CHECK(text.contains("Frame cap fps"));

	// From 1024 bins to 262144
	tester.Pick(kBinsRow, 0, 9);
	CHECK_EQUAL(tester.settings.spectrum.transform.size, 1024);
	tester.Pick(kWindowRow, 0, 3);
	CHECK(tester.settings.spectrum.transform.window == dsp::WindowFunction::Hann);
	tester.gui.Click(tester.Keys(kAveragingRow).back());
	CHECK_EQUAL(tester.settings.spectrum.averagedLines, 8);
	tester.gui.Click(tester.Keys(kAveragingRow).front());
	CHECK_EQUAL(tester.settings.spectrum.averagedLines, 1);
	tester.gui.Click(tester.Keys(kLineRateRow).back());
	CHECK_EQUAL(tester.settings.spectrum.transform.lineRate, 100);

	tester.Pick(kPaletteRow, 2, 6);
	CHECK_EQUAL(ui::WaterfallPalettes()[static_cast<size_t>(tester.settings.palette)].name, std::string("Crimson"));
	tester.gui.Click(tester.Keys(kSpeedRow).back());
	CHECK_EQUAL(tester.settings.spectrum.linesPerRow, 8);
	// 500 rows of 8 lines each, 100 lines a second
	CHECK(tester.gui.ReadText().contains(
		"One row per 8 lines, keeping the strongest, so short bursts survive · ≈ 40 s on screen"));
	tester.gui.Click(tester.Keys(kLineRateRow).front());
	CHECK(tester.gui.ReadText().contains("≈ 7 min on screen"));
}

TEST(DisplayPopoverCapsFramesAtFractionsOfTheRefreshRate)
{
	DisplayPopoverTester tester;
	tester.Open();
	CHECK(tester.gui.ReadText().contains("Fractions of the display's 60 Hz"));
	const std::vector<ImVec2> keys = tester.Keys(kFrameCapRow);
	CHECK_EQUAL(keys.size(), 4u);
	if (keys.size() != 4)
		return;
	// The unit stands in the middle of the keys' row
	const ImRect unit = test::ImGuiTester::Extent(bevel::GetStyle().colors.mutedText,
		ImRect(keys.back().x + 20, keys.back().y - 10, 400, keys.back().y + 10));
	CHECK_NEAR(unit.GetCenter().y, keys.back().y, 2.0f);
	tester.gui.Click(keys.front());
	CHECK_EQUAL(tester.settings.refreshesPerFrame, 4);
	tester.gui.Click(keys[2]);
	CHECK_EQUAL(tester.settings.refreshesPerFrame, 2);
	tester.gui.Click(keys.back());
	CHECK_EQUAL(tester.settings.refreshesPerFrame, 1);

	tester.facts.refreshRate = 143.9f;
	tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("Fractions of the display's 144 Hz"));
	// At 240 Hz the keys read 60, 80 and 120, which is wider than 30
	tester.facts.refreshRate = 240;
	tester.gui.Frame();
	CHECK(tester.Keys(kFrameCapRow).back().x > keys.back().x);
	// Without a waterfall on the screen, nothing is said of its time
	tester.facts.waterfallRows = 0;
	tester.gui.Frame();
	CHECK(!tester.gui.ReadText().contains("on screen"));
}
