// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/FrequencyDial.hpp>

using bevel::DialState;
using bevel::FrequencyDial;

struct DialTester
{
	// The middle of a place, counted from the left: eleven digits and three points
	ImVec2 Place(int index) const
	{
		const float padding = 1 + 8;
		ImGui::PushFont(bevel::GetStyle().fonts.regular, 17);
		const float width = std::round(ImGui::GetFont()->CalcTextSizeA(17, FLT_MAX, 0, "0").x + 2);
		ImGui::PopFont();
		return {origin.x + padding + width * (static_cast<float>(index) + 0.5f), origin.y + 13};
	}

	FrequencyDial dial{"dial"};
	int64_t hz = 98'700'000;
	int64_t lowest = 1'000'000;
	int64_t highest = 6'000'000'000;
	DialState state = DialState::Normal;
	int changeCount = 0;
	ImVec2 origin;
	test::ImGuiTester gui{[this]
	{
		origin = ImGui::GetCursorScreenPos();
		changeCount += dial.Render(hz, lowest, highest, state) ? 1 : 0;
	}};
};

TEST(DialStepsTheDigitUnderTheMouse)
{
	DialTester tester;
	// 00.098.700.000: from the 10 GHz down to the 1 Hz
	const int64_t steps[] = {10'000'000'000, 1'000'000'000, 0, 100'000'000, 10'000'000, 1'000'000, 0, 100'000, 10'000,
		1000, 0, 100, 10, 1};
	tester.lowest = 0;
	tester.highest = 99'999'999'999;
	for (int place = 0; place < 14; ++place)
	{
		tester.hz = 98'700'000;
		tester.gui.MoveTo(tester.Place(place));
		CHECK(tester.dial.IsHovered());
		tester.gui.Wheel(1);
		CHECK_EQUAL(tester.hz, 98'700'000 + steps[place]);
		tester.gui.Wheel(2);
		CHECK_EQUAL(tester.hz, 98'700'000 + 3 * steps[place]);
		tester.gui.Wheel(-3);
		CHECK_EQUAL(tester.hz, 98'700'000);
	}
	tester.gui.MoveTo({900, 600});
	CHECK(!tester.dial.IsHovered());
	tester.gui.Wheel(1);
	CHECK_EQUAL(tester.hz, 98'700'000);
	CHECK_EQUAL(tester.changeCount, 12 * 3 - 3);
}

TEST(DialCarriesAndStopsAtItsEnds)
{
	DialTester tester;
	tester.hz = 999'950'000;
	tester.gui.MoveTo(tester.Place(8)); // 10 kHz
	for (int i = 0; i < 5; ++i)
		tester.gui.Wheel(1);
	CHECK_EQUAL(tester.hz, 1'000'000'000);
	tester.gui.Wheel(-1);
	CHECK_EQUAL(tester.hz, 999'990'000);

	tester.gui.MoveTo(tester.Place(1)); // 1 GHz
	tester.gui.Wheel(20);
	CHECK_EQUAL(tester.hz, 6'000'000'000);
	const int changeCount = tester.changeCount;
	tester.gui.Wheel(1);
	CHECK_EQUAL(tester.changeCount, changeCount);
	tester.gui.Wheel(-20);
	CHECK_EQUAL(tester.hz, 1'000'000);

	// With an up-converter, the lowest RF is below zero
	tester.lowest = -124'000'000;
	tester.gui.MoveTo(tester.Place(3));
	tester.gui.Wheel(-1);
	CHECK_EQUAL(tester.hz, -99'000'000);
	tester.gui.Wheel(1);
	CHECK_EQUAL(tester.hz, 1'000'000);
}

TEST(DialAddsUpPartsOfANotch)
{
	DialTester tester;
	tester.gui.MoveTo(tester.Place(5));
	for (int i = 0; i < 3; ++i)
		tester.gui.Wheel(0.25f);
	CHECK_EQUAL(tester.hz, 98'700'000);
	tester.gui.Wheel(0.25f);
	CHECK_EQUAL(tester.hz, 99'700'000);
	// What is left over belongs to the digit where it began
	tester.gui.Wheel(0.75f);
	tester.gui.MoveTo(tester.Place(4));
	tester.gui.Wheel(0.25f);
	CHECK_EQUAL(tester.hz, 99'700'000);
}

TEST(DialTakesATypedFrequency)
{
	DialTester tester;
	tester.gui.Click(tester.Place(5));
	// The text is selected, so typing replaces it
	tester.gui.Type("145.5");
	CHECK_EQUAL(tester.hz, 98'700'000);
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.hz, 145'500'000);
	CHECK_EQUAL(tester.changeCount, 1);
	// And the wheel works again
	tester.gui.MoveTo(tester.Place(5));
	tester.gui.Wheel(1);
	CHECK_EQUAL(tester.hz, 146'500'000);

	// Without any typing, it stays the same
	tester.gui.Click(tester.Place(5));
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.hz, 146'500'000);

	tester.gui.Click(tester.Place(5));
	tester.gui.Type("7074k");
	tester.gui.Key(ImGuiKey_Escape);
	CHECK_EQUAL(tester.hz, 146'500'000);

	tester.gui.Click(tester.Place(5));
	tester.gui.Type("7074k");
	tester.gui.Click({900, 600});
	CHECK_EQUAL(tester.hz, 146'500'000);

	// Beyond the end
	tester.gui.Click(tester.Place(5));
	tester.gui.Type("7 GHz");
	tester.gui.Key(ImGuiKey_KeypadEnter);
	CHECK_EQUAL(tester.hz, 6'000'000'000);

	// Nonsense can be corrected
	tester.gui.Click(tester.Place(5));
	tester.gui.Type("radio");
	tester.gui.Key(ImGuiKey_Enter);
	tester.gui.Frame();
	tester.gui.Type("7074k");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.hz, 7'074'000);
}

TEST(DialIgnoresTheUserUnlessItIsNormal)
{
	DialTester tester;
	for (const DialState state : {DialState::Locked, DialState::Disabled, DialState::Empty})
	{
		tester.state = state;
		tester.gui.MoveTo(tester.Place(5));
		CHECK(tester.dial.IsHovered());
		tester.gui.Wheel(1);
		tester.gui.Click(tester.Place(5));
		tester.gui.Type("145.5");
		tester.gui.Key(ImGuiKey_Enter);
	}
	// It is locked while the user types
	tester.state = DialState::Normal;
	tester.gui.Click(tester.Place(5));
	tester.gui.Type("145.5");
	tester.state = DialState::Locked;
	tester.gui.Key(ImGuiKey_Enter);
	tester.state = DialState::Normal;
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.hz, 98'700'000);
	CHECK_EQUAL(tester.changeCount, 0);
}

TEST(DialZeroesFromTheDigitUnderTheMouse)
{
	DialTester tester;
	const auto rightClick = [&tester](int place, int64_t hz)
	{
		tester.hz = hz;
		tester.changeCount = 0;
		tester.gui.MoveTo(tester.Place(place));
		tester.gui.Press(ImGuiMouseButton_Right);
		tester.gui.Release(ImGuiMouseButton_Right);
		return tester.hz;
	};
	// 00.008.625.000: the 6, the 2 and the 5
	CHECK_EQUAL(rightClick(7, 8'625'000), 8'000'000);
	CHECK_EQUAL(tester.changeCount, 1);
	CHECK_EQUAL(rightClick(8, 8'625'000), 8'600'000);
	CHECK_EQUAL(rightClick(9, 8'625'000), 8'620'000);
	CHECK_EQUAL(rightClick(13, 8'625'111), 8'625'110);
	// Nothing but zeros would be left: the 8, the zeros in front of it, and a point
	for (const int place : {5, 4, 0, 6})
	{
		CHECK_EQUAL(rightClick(place, 8'625'000), 8'625'000);
		CHECK_EQUAL(tester.changeCount, 0);
	}
	// Already zero
	CHECK_EQUAL(rightClick(11, 8'625'000), 8'625'000);
	CHECK_EQUAL(tester.changeCount, 0);

	tester.lowest = 94'000'000;
	CHECK_EQUAL(rightClick(5, 98'700'000), 94'000'000);
	tester.lowest = -9'000'000'000;
	CHECK_EQUAL(rightClick(7, -8'625'000), -8'000'000);
	tester.state = DialState::Locked;
	CHECK_EQUAL(rightClick(7, 8'625'000), 8'625'000);
}

TEST(DialHidesThePointerOverADigit)
{
	DialTester tester;
	tester.gui.MoveTo(tester.Place(4));
	CHECK_EQUAL(ImGui::GetMouseCursor(), ImGuiMouseCursor_None);
	// The unit
	tester.gui.MoveTo(tester.Place(14));
	CHECK(tester.dial.IsHovered());
	CHECK_EQUAL(ImGui::GetMouseCursor(), ImGuiMouseCursor_Arrow);
	tester.state = DialState::Locked;
	tester.gui.MoveTo(tester.Place(4));
	CHECK(tester.dial.IsHovered());
	CHECK_EQUAL(ImGui::GetMouseCursor(), ImGuiMouseCursor_Arrow);
}

TEST(DialUnderstandsUnits)
{
	CHECK(FrequencyDial::Parse("145.5") == 145'500'000);
	CHECK(FrequencyDial::Parse(" 145,5 MHz ") == 145'500'000);
	CHECK(FrequencyDial::Parse("98") == 98'000'000);
	CHECK(FrequencyDial::Parse("7074k") == 7'074'000);
	CHECK(FrequencyDial::Parse("7074 KHZ") == 7'074'000);
	CHECK(FrequencyDial::Parse("10.489550000g") == 10'489'550'000);
	CHECK(FrequencyDial::Parse("433.920001M") == 433'920'001);
	CHECK(FrequencyDial::Parse("1000000 Hz") == 1'000'000);
	CHECK(FrequencyDial::Parse("-27") == -27'000'000);
	for (const char* const text : {"", "k", "Hz", "1.2.3", "5x", "5 kk", "inf", "nan", "1e3", "99999999999999 G", "."})
		CHECK(!FrequencyDial::Parse(text));
}
