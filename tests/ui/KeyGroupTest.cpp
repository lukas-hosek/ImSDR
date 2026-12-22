// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/KeyGroup.hpp>

// Icons in colours of their own, to tell which one a key shows
static constexpr ImU32 kIcon = IM_COL32(1, 2, 3, 255);
static constexpr ImU32 kIconOn = IM_COL32(4, 5, 6, 255);

static void DrawTestIcon(ImDrawList* draw, const ImRect& key, ImU32)
{
	bevel::icons::DrawStop(draw, key, kIcon);
}

static void DrawTestIconOn(ImDrawList* draw, const ImRect& key, ImU32)
{
	bevel::icons::DrawStop(draw, key, kIconOn);
}

// The first key has a second icon, the other one doesn't
struct KeyGroupTester
{
	bool Shows(ImU32 icon, size_t key) const
	{
		return test::ImGuiTester::ColorAt(keys.KeyRect(key).GetCenter()) == icon;
	}
	void Set(uint32_t newOnMask, uint32_t newDisabledMask)
	{
		onMask = newOnMask;
		disabledMask = newDisabledMask;
		gui.Frame();
	}

	uint32_t onMask = 0;
	uint32_t disabledMask = 0;
	bevel::KeyGroup keys{"keys", {{.label = "two", .icon = DrawTestIcon, .iconOn = DrawTestIconOn},
		{.label = "one", .icon = DrawTestIcon}}};
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorPos({8, 8});
		(void)keys.Render(onMask, disabledMask);
	}};
};

TEST(KeyShowsItsSecondIconWhileItIsOn)
{
	KeyGroupTester tester;
	for (const uint32_t disabledMask : {0u, 3u})
	{
		tester.Set(0, disabledMask);
		CHECK(tester.Shows(kIcon, 0));
		CHECK(tester.Shows(kIcon, 1));
		tester.Set(3, disabledMask);
		CHECK(tester.Shows(kIconOn, 0));
		CHECK(tester.Shows(kIcon, 1));
	}
}

// Held down, it isn't on yet
TEST(KeyKeepsItsFirstIconWhileItIsHeld)
{
	KeyGroupTester tester;
	tester.gui.MoveTo(tester.keys.KeyRect(0).GetCenter());
	tester.gui.Press();
	CHECK(tester.Shows(kIcon, 0));
	tester.gui.Release();
}

// The same body, with the shackle of the open one higher and ending in the air on the right
TEST(PadlockIconsDifferInTheirShackle)
{
	static constexpr ImRect kKey(100, 100, 123, 123);
	static constexpr ImU32 kColor = IM_COL32(7, 8, 9, 255);
	bevel::IconPainter icon = nullptr;
	test::ImGuiTester gui{[&icon]
	{
		if (icon != nullptr)
			icon(ImGui::GetWindowDrawList(), kKey, kColor);
	}};
	const auto shows = [](ImVec2 fromCentre)
	{
		return test::ImGuiTester::ColorAt(kKey.GetCenter() + fromCentre) == kColor;
	};
	const ImVec2 body(0, 3);
	const ImVec2 leftOfShackle(-3, -2);
	const ImVec2 rightOfShackle(3, -2);

	icon = bevel::icons::DrawPadlock;
	gui.Frame();
	const float closedTop = test::ImGuiTester::Extent(kColor).Min.y;
	CHECK(shows(body) && shows(leftOfShackle) && shows(rightOfShackle));

	icon = bevel::icons::DrawPadlockOpen;
	gui.Frame();
	const ImRect open = test::ImGuiTester::Extent(kColor);
	CHECK(open.Min.y < closedTop);
	CHECK(shows(body) && shows(leftOfShackle) && !shows(rightOfShackle));
	CHECK(kKey.Contains(open));
}
