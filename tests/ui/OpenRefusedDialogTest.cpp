// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/OpenRefusedDialog.hpp"

#include <imgui_bevel/Style.hpp>
#include <string>
#include <vector>

struct OpenRefusedTester
{
	bool IsShown() { return gui.ReadText().contains("CAN'T OPEN THE RECORDING"); }

	// The only control, at the right end of the last row
	std::vector<ImVec2> FindKeys()
	{
		gui.Frame();
		const ImRect frame = test::ImGuiTester::Extent(bevel::GetStyle().colors.popoverBg);
		return gui.FindControls({frame.Max.x - 30, frame.GetCenter().y}, {frame.Max.x - 30, frame.Max.y - 4});
	}

	ui::OpenRefusedDialog dialog;
	int clickCount = 0; // of a button behind the dialog
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorScreenPos({20, 20});
		clickCount += ImGui::Button("behind", {100, 30});
		dialog.Render(ImRect(0, 0, 1000, 700));
	}};
};

TEST(OpenRefusedDialogTellsWhy)
{
	OpenRefusedTester tester;
	CHECK(!tester.IsShown());
	tester.gui.Click({50, 30});
	CHECK_EQUAL(tester.clickCount, 1);

	tester.dialog.Show("/somewhere/Žluť 40 m.sigmf-meta", "It has real samples. ImSDR only plays IQ.");
	CHECK(tester.IsShown());
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("Žluť 40 m.sigmf-meta"));
	CHECK(!text.contains("somewhere"));
	CHECK(text.contains("It has real samples. ImSDR only plays IQ."));
	const ImRect frame = test::ImGuiTester::Extent(bevel::GetStyle().colors.popoverBg);
	CHECK_NEAR(frame.GetCenter().x, 500, 1);
	CHECK_NEAR(frame.GetCenter().y, 350, 1);
}

TEST(OnlyOkClosesTheOpenRefusedDialog)
{
	OpenRefusedTester tester;
	tester.dialog.Show("a.ziq", "ImSDR doesn't play .ziq files.");
	CHECK(tester.IsShown());
	tester.gui.Click({50, 30});
	CHECK_EQUAL(tester.clickCount, 0);
	CHECK(tester.IsShown());
	const std::vector<ImVec2> keys = tester.FindKeys();
	CHECK_EQUAL(keys.size(), 1u);
	tester.gui.Click(keys[0]);
	CHECK(!tester.IsShown());
	tester.gui.Click({50, 30});
	CHECK_EQUAL(tester.clickCount, 1);

	// The next file, and another one before the user has closed it
	tester.dialog.Show("b.wav", "ImSDR doesn't play .wav files.");
	CHECK(tester.gui.ReadText().contains("b.wav"));
	tester.dialog.Show("c.cs8", "It has no samples.");
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("c.cs8"));
	CHECK(!text.contains("b.wav"));
	tester.gui.Click(tester.FindKeys().at(0));
	CHECK(!tester.IsShown());
}
