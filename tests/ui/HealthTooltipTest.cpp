// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/HealthTooltip.hpp"

#include <imgui_bevel/Style.hpp>
#include <string>
#include <vector>

// Above a status bar at y = 610, as the plate StatusTooltip has it
struct HealthTooltipTester
{
	static bool IsEmpty(const ImRect& extent) { return extent.Min.x > extent.Max.x; }
	static ImRect Amber() { return test::ImGuiTester::Extent(bevel::GetStyle().colors.warn); }
	// The raised frame above the bottom edge of the area, and the notch below it
	static ImRect Frame() { return test::ImGuiTester::Extent(bevel::GetStyle().colors.popoverBg, {0, 0, 1000, 600}); }
	static ImRect Notch() { return test::ImGuiTester::Extent(bevel::GetStyle().colors.popoverBg, {0, 601, 1000, 700}); }

	static constexpr ImVec2 kAnchor{300, 610};

	std::vector<ui::ModuleHealth> modules{{"HackRF One", {.fill = 0.08f}}, {"Radio 1", {.fill = 0.12f}}};
	dsp::QueueHealth spectrum{.fill = 0.35f, .gaps = 14};
	bool isShown = true;
	ui::HealthTooltip tooltip;
	test::ImGuiTester gui{[this]
	{
		if (isShown)
			tooltip.Render(ImRect(8, 8, 992, 600), kAnchor, modules, spectrum);
	}};
};

TEST(HealthTooltipDescribesTheGaps)
{
	CHECK_EQUAL(ui::HealthTooltip::DescribeGaps({}), std::string("0"));
	CHECK_EQUAL(ui::HealthTooltip::DescribeGaps({.gaps = 1, .longestGap = 0.21}), std::string("1 gap, 210 ms"));
	CHECK_EQUAL(
		ui::HealthTooltip::DescribeGaps({.gaps = 2, .longestGap = 0.0016}), std::string("2 gaps, longest 1.6 ms"));
	CHECK_EQUAL(
		ui::HealthTooltip::DescribeGaps({.gaps = 5, .longestGap = 1.25}), std::string("5 gaps, longest 1.2 s"));
}

TEST(HealthTooltipShowsEachModuleAndTheSpectrumApart)
{
	HealthTooltipTester tester;
	const std::string text = tester.gui.ReadText();
	CHECK(text.find("MODULE BUFFER DROPPED\nHackRF One 8 % 0\nRadio 1 12 % 0\nSpectrum 35 % 14 skipped") !=
		std::string::npos);
	CHECK(HealthTooltipTester::IsEmpty(HealthTooltipTester::Amber()));

	// On the bottom edge of the area, with the notch pointing at the anchor. The fill stops short of the frame's edge.
	const ImRect frame = HealthTooltipTester::Frame();
	CHECK_NEAR(frame.Max.y, 600, 3);
	CHECK_NEAR(frame.GetCenter().x, HealthTooltipTester::kAnchor.x, 1);
	CHECK_NEAR(frame.GetWidth(), 480, 1);
	const ImRect notch = HealthTooltipTester::Notch();
	CHECK_NEAR(notch.GetCenter().x, HealthTooltipTester::kAnchor.x, 1);
	CHECK(notch.Max.y < HealthTooltipTester::kAnchor.y);

	// The spectrum's row in muted text, with the room of a rule between it and the modules' rows
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImRect moduleText = test::ImGuiTester::Extent(colors.valueText, frame);
	const ImRect spectrumText =
		test::ImGuiTester::Extent(colors.mutedText, ImRect(frame.Min.x, moduleText.Max.y, frame.Max.x, frame.Max.y));
	CHECK(spectrumText.Min.y - moduleText.Max.y > 15);

	// Only while it is rendered
	tester.isShown = false;
	CHECK(tester.gui.ReadText().find("MODULE") == std::string::npos);
	CHECK(HealthTooltipTester::IsEmpty(HealthTooltipTester::Frame()));
}

TEST(HealthTooltipTurnsAmberWhereSamplesWereLost)
{
	HealthTooltipTester tester;
	tester.modules[1].queue = {.fill = 1, .gaps = 1, .longestGap = 0.21};
	CHECK(tester.gui.ReadText().find("Radio 1 100 % 1 gap, 210 ms") != std::string::npos);
	// The percentage and the gaps, in the radio's row. The meter's warning is a gradient, which Extent doesn't see.
	const ImRect amber = HealthTooltipTester::Amber();
	CHECK(!HealthTooltipTester::IsEmpty(amber));
	CHECK(amber.GetHeight() <= 20);
	CHECK(amber.GetWidth() > 150);

	// The gaps alone, while the queue isn't full
	tester.modules[1].queue.fill = 0.5f;
	tester.gui.Frame();
	const ImRect gaps = HealthTooltipTester::Amber();
	CHECK(gaps.Min.x > amber.Min.x + 100);
	CHECK_NEAR(gaps.Max.x, amber.Max.x, 1);

	// The spectrum never warns
	tester.modules[1].queue = {};
	tester.spectrum = {.fill = 1, .gaps = 3, .longestGap = 0.5};
	CHECK(tester.gui.ReadText().find("Spectrum 100 % 3 skipped") != std::string::npos);
	CHECK(HealthTooltipTester::IsEmpty(HealthTooltipTester::Amber()));
}
