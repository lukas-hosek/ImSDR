// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <imgui_bevel/ComboBox.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/NumberField.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <imgui_bevel/StopSlider.hpp>
#include <imgui_bevel/Style.hpp>

// A slider, a list and a number, between two buttons that aren't greyed out with them
struct GreyedOutTester
{
	static constexpr float kRowHeight = 50;

	static ImVec2 Row(int index) { return {100, kRowHeight * static_cast<float>(index) + 15}; }
	// The highest alpha among what is drawn in a row
	static ImU32 HighestAlpha(int row)
	{
		ImU32 highest = 0;
		for (const ImDrawVert& vertex : ImGui::GetDrawData()->CmdLists[0]->VtxBuffer)
		{
			const float top = kRowHeight * static_cast<float>(row);
			// Without the border of the window
			if (vertex.pos.x > 2 && vertex.pos.x < 300 && vertex.pos.y > top && vertex.pos.y < top + 40)
				highest = std::max(highest, (vertex.col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT);
		}
		return highest;
	}
	void ClickEverything()
	{
		for (int row = 0; row < 5; ++row)
			gui.Click(Row(row));
		gui.Type("7");
		gui.Click({900, 600});
	}

	bool isGreyedOut = true;
	int stop = 0;
	int option = 0;
	const std::vector<std::string> options = {"one", "two"};
	double number = 1;
	int clickCount = 0;
	bevel::StopSlider slider{"slider"};
	bevel::ComboBox list{"list"};
	bevel::NumberField field{"field"};
	bevel::PushButton firstButton{"First"};
	bevel::PushButton lastButton{"Last"};
	test::ImGuiTester gui{[this]
	{
		ImGui::PushItemWidth(200);
		ImGui::SetCursorPos({80, 4});
		clickCount += firstButton.Render() ? 1 : 0;
		{
			const bevel::GreyedOut greyedOut(isGreyedOut);
			ImGui::SetCursorPos({4, kRowHeight + 4});
			(void)slider.Render(stop, 3, "text");
			ImGui::SetCursorPos({4, kRowHeight * 2 + 4});
			(void)list.Render(option, options);
			ImGui::SetCursorPos({4, kRowHeight * 3 + 4});
			(void)field.Render(number, 0, 100);
		}
		ImGui::SetCursorPos({80, kRowHeight * 4 + 4});
		clickCount += lastButton.Render() ? 1 : 0;
		ImGui::PopItemWidth();
	}};
};

TEST(GreyedOutControlsFadeAndCantBeUsed)
{
	GreyedOutTester tester;
	const ImU32 faded = static_cast<ImU32>(std::lround(255 * bevel::kGreyedOutAlpha));
	tester.ClickEverything();
	CHECK_EQUAL(tester.stop, 0);
	CHECK(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
	CHECK_EQUAL(tester.number, 1.0);
	for (int row = 1; row < 4; ++row)
	{
		CHECK(!tester.gui.CanUse(GreyedOutTester::Row(row)));
		CHECK_EQUAL(GreyedOutTester::HighestAlpha(row), faded);
	}
	// What comes before and after isn't touched
	CHECK_EQUAL(tester.clickCount, 2);
	CHECK_EQUAL(GreyedOutTester::HighestAlpha(0), 255u);
	CHECK_EQUAL(GreyedOutTester::HighestAlpha(4), 255u);
	CHECK_EQUAL(ImGui::GetStyle().Alpha, 1.0f);

	tester.isGreyedOut = false;
	tester.gui.Frame();
	for (int row = 1; row < 4; ++row)
	{
		CHECK(tester.gui.CanUse(GreyedOutTester::Row(row)));
		CHECK_EQUAL(GreyedOutTester::HighestAlpha(row), 255u);
	}
	tester.gui.Click(GreyedOutTester::Row(1));
	CHECK_EQUAL(tester.stop, 1);
	tester.gui.Click(GreyedOutTester::Row(3));
	tester.gui.Type("7");
	CHECK_EQUAL(tester.number, 7.0);
}

TEST(GreyedOutSliderLetsGoOfTheMouse)
{
	GreyedOutTester tester;
	tester.isGreyedOut = false;
	tester.gui.MoveTo(GreyedOutTester::Row(1));
	tester.gui.Press();
	CHECK_EQUAL(tester.stop, 1);
	tester.isGreyedOut = true;
	tester.gui.Frame();
	tester.gui.MoveTo(GreyedOutTester::Row(1) + ImVec2(100, 0));
	CHECK_EQUAL(tester.stop, 1);
	tester.gui.Release();
}

TEST(ButtonRowCanBeGreyedOut)
{
	bevel::PushButton button("Reset");
	bool isDisabled = true;
	int clickCount = 0;
	test::ImGuiTester gui{[&]
	{
		clickCount += bevel::Form::ButtonRow("note", button, isDisabled) ? 1 : 0;
	}};
	const ImVec2 position(970, 18);
	gui.Click(position);
	CHECK_EQUAL(clickCount, 0);
	CHECK(!gui.CanUse(position));
	isDisabled = false;
	gui.Click(position);
	CHECK_EQUAL(clickCount, 1);
}

TEST(LockNoteHasAPadlockBeforeItsText)
{
	test::ImGuiTester gui{[] { bevel::Form::LockNote("a reason"); }};
	CHECK(gui.ReadText().contains("a reason"));
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImRect padlock = test::ImGuiTester::Extent(colors.valueText, ImRect(0, 0, 300, 60));
	const ImRect text = test::ImGuiTester::Extent(colors.mutedText, ImRect(0, 0, 300, 60));
	CHECK(padlock.GetWidth() > 4);
	CHECK(padlock.Max.x < text.Min.x);
	// On the same line
	CHECK(padlock.GetCenter().y >= text.Min.y && padlock.Max.y <= text.Max.y);
}
