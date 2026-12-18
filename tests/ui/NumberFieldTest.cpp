// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/NumberField.hpp>

struct NumberFieldTester
{
	// Replaces the whole text, as a click into the field selects it
	void Enter(const char* text)
	{
		gui.Click({900, 600});
		gui.Click({50, 20});
		gui.Type(text);
	}

	bevel::NumberField field{"number"};
	double value = 1.5;
	int changeCount = 0;
	// Where the field ends, and where the text that the user types does
	float right = 0;
	float textRight = 0;
	test::ImGuiTester gui{[this]
	{
		right = ImGui::GetCursorScreenPos().x + 200;
		ImGui::SetNextItemWidth(200);
		changeCount += field.Render(value, -100, 100) ? 1 : 0;
		textRight = ImGui::GetItemRectMax().x;
	}};
};

TEST(NumberFieldChangesWithEveryKey)
{
	NumberFieldTester tester;
	tester.Enter("-");
	CHECK_EQUAL(tester.value, 1.5); // not a number yet
	tester.gui.Type("2");
	CHECK_EQUAL(tester.value, -2);
	tester.gui.Type(".");
	tester.gui.Type("2");
	tester.gui.Type("5");
	CHECK_EQUAL(tester.value, -2.25);
	CHECK_EQUAL(tester.changeCount, 3);
	tester.gui.Key(ImGuiKey_Backspace);
	CHECK_EQUAL(tester.value, -2.2);
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.value, -2.2);
	tester.Enter("+3");
	CHECK_EQUAL(tester.value, 3);
}

TEST(NumberFieldLeavesRoomForItsUnit)
{
	NumberFieldTester tester;
	tester.gui.Frame();
	CHECK_EQUAL(tester.textRight, tester.right);
	tester.field.SetUnit("MHz");
	tester.gui.Frame();
	// Three letters and a gap
	CHECK(tester.textRight < tester.right - 20);
	tester.Enter("7");
	CHECK_EQUAL(tester.value, 7);
}

TEST(NumberFieldBringsTheOldNumberBack)
{
	NumberFieldTester tester;
	tester.Enter("42");
	CHECK_EQUAL(tester.value, 42);
	tester.gui.Key(ImGuiKey_Escape);
	CHECK_EQUAL(tester.value, 1.5);
}

TEST(NumberFieldIgnoresWhatIsNoNumber)
{
	NumberFieldTester tester;
	for (const char* const text : {"-", "+", ".", "1-2", "1.2.3", "2*3", "abc"})
	{
		tester.Enter(text);
		CHECK(tester.value == 1.5 || tester.value == 1);
		tester.value = 1.5;
	}
	// The text that was left over is gone
	tester.Enter("7");
	CHECK_EQUAL(tester.value, 7);
	// An empty one isn't zero
	tester.gui.Key(ImGuiKey_Backspace);
	CHECK_EQUAL(tester.value, 7);
}

TEST(NumberFieldStaysWithinItsLimits)
{
	NumberFieldTester tester;
	tester.Enter("5000");
	CHECK_EQUAL(tester.value, 100);
	tester.Enter("-5000");
	CHECK_EQUAL(tester.value, -100);
	tester.Enter("0.1");
	CHECK_EQUAL(tester.value, 0.1);
}

TEST(NumberFieldLeavesAnotherChangeAloneWhileEditing)
{
	NumberFieldTester tester;
	tester.Enter("42");
	tester.value = 7;
	tester.gui.Frame();
	tester.gui.Frame();
	CHECK_EQUAL(tester.value, 7);
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.value, 7);
	CHECK_EQUAL(tester.gui.ReadText(), "{ 7.0 }");
}

TEST(NumberFieldShowsWhatElseChangesTheNumber)
{
	NumberFieldTester tester;
	const auto shown = [&tester](double value)
	{
		tester.value = value;
		return tester.gui.ReadText();
	};
	CHECK_EQUAL(shown(3), "{ 3.0 }");
	CHECK_EQUAL(shown(-12.25), "{ -12.25 }");
	CHECK_EQUAL(shown(-0.0), "{ 0.0 }");
	CHECK_EQUAL(shown(0.1), "{ 0.1 }");
	// No room for it
	CHECK_EQUAL(shown(1e200), "{ }");
}
