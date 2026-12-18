// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Popover.hpp>
#include <imgui_internal.h>

#include <array>
#include <cmath>
#include <string>
#include <utility>

using bevel::Popover;
using bevel::PopoverEdge;
using bevel::PopoverHint;

constexpr float kWidth = 200;

// A popover whose content is as tall as the test wants
class PopoverTester final
{
public:
	PopoverTester(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint, float height)
		: area(area), edge(edge), anchor(anchor), hint(hint), height(height)
	{
	}

	void Render()
	{
		if (shouldOpen)
			_popover.Open();
		shouldOpen = false;
		isOpen = _popover.Begin(area, edge, anchor, hint);
		if (!isOpen)
			return;
		const ImGuiWindow* const window = ImGui::GetCurrentWindow();
		isShown = !window->Hidden;
		frame = window->Rect();
		hasScrollbar = window->ScrollbarY;
		FindNotch(*window->DrawList);
		ImGui::Dummy(ImVec2(10, height - 2 * window->WindowPadding.y));
		if (hasTextField)
			ImGui::InputText("##text", _text.data(), _text.size());
		_popover.End();
	}

	ImRect area;
	PopoverEdge edge;
	ImVec2 anchor;
	PopoverHint hint;
	float height; // of the whole popover
	bool hasTextField = false;

	bool shouldOpen = true;
	bool isOpen = false;
	bool isShown = false;
	bool hasScrollbar = false;
	ImRect frame;
	ImVec2 notch; // the middle of its part outside of the frame

private:
	// Nothing else outside of the frame has the colour of its surface
	void FindNotch(const ImDrawList& draw)
	{
		ImRect inside = frame;
		inside.Expand(1);
		ImVec2 min(FLT_MAX, FLT_MAX);
		ImVec2 max(-FLT_MAX, -FLT_MAX);
		for (const ImDrawVert& vertex : draw.VtxBuffer)
		{
			if (vertex.col != bevel::GetStyle().colors.popoverBg || inside.Contains(vertex.pos))
				continue;
			min = ImMin(min, vertex.pos);
			max = ImMax(max, vertex.pos);
		}
		notch = (min + max) / 2;
	}

	Popover _popover{"popover", kWidth};
	std::array<char, 8> _text{};
};

// The scenes of the design, with a top bar of 36 px or a sidebar of 120 px
TEST(PopoverFollowsThePlacementRule)
{
	struct Scene
	{
		ImRect area;
		PopoverEdge edge;
		ImVec2 anchor;
		PopoverHint hint;
		float height;
		ImRect frame;
		float notch; // along the edge
	};
	const ImRect below(8, 44, 372, 232);
	const ImRect right(128, 8, 372, 232);
	const Scene scenes[] = {
		{below, PopoverEdge::Top, {300, 18}, PopoverHint::Left, 120, {113, 44, 313, 164}, 300},
		{below, PopoverEdge::Top, {190, 18}, PopoverHint::Centre, 120, {90, 44, 290, 164}, 190},
		{below, PopoverEdge::Top, {80, 18}, PopoverHint::Right, 120, {67, 44, 267, 164}, 80},
		// No room to the right
		{below, PopoverEdge::Top, {330, 18}, PopoverHint::Right, 120, {172, 44, 372, 164}, 330},
		{right, PopoverEdge::Left, {104, 60}, PopoverHint::Bottom, 150, {128, 47, 328, 197}, 60},
		{right, PopoverEdge::Left, {104, 192}, PopoverHint::Bottom, 150, {128, 82, 328, 232}, 192},
		{{8, 8, 372, 196}, PopoverEdge::Bottom, {330, 222}, PopoverHint::Left, 120, {143, 76, 343, 196}, 330},
		{{8, 8, 250, 232}, PopoverEdge::Right, {270, 200}, PopoverHint::Top, 150, {50, 63, 250, 213}, 200},
		// Too tall
		{{128, 40, 372, 200}, PopoverEdge::Left, {104, 120}, PopoverHint::Centre, 260, {128, 40, 328, 200}, 120},
		// The key is past the end of the edge
		{{120, 44, 372, 232}, PopoverEdge::Top, {60, 18}, PopoverHint::Centre, 120, {120, 44, 320, 164}, 133},
	};
	for (const Scene& scene : scenes)
	{
		PopoverTester popover(scene.area, scene.edge, scene.anchor, scene.hint, scene.height);
		test::ImGuiTester tester([&popover] { popover.Render(); });
		tester.Frame();
		CHECK_EQUAL(bevel::Bevel::NotchMargin(), 13.0f);
		CHECK(popover.isOpen && popover.isShown);
		CHECK_EQUAL(popover.frame.Min.x, scene.frame.Min.x);
		CHECK_EQUAL(popover.frame.Min.y, scene.frame.Min.y);
		CHECK_EQUAL(popover.frame.Max.x, scene.frame.Max.x);
		CHECK_EQUAL(popover.frame.Max.y, scene.frame.Max.y);
		CHECK_EQUAL(popover.hasScrollbar, scene.height > scene.area.GetHeight());
		const bool isSideways = scene.edge == PopoverEdge::Left || scene.edge == PopoverEdge::Right;
		CHECK_NEAR(isSideways ? popover.notch.y : popover.notch.x, scene.notch, 0.5);
		// On the side of the key
		switch (scene.edge)
		{
		case PopoverEdge::Left: CHECK(popover.notch.x < popover.frame.Min.x); break;
		case PopoverEdge::Right: CHECK(popover.notch.x > popover.frame.Max.x); break;
		case PopoverEdge::Top: CHECK(popover.notch.y < popover.frame.Min.y); break;
		case PopoverEdge::Bottom: CHECK(popover.notch.y > popover.frame.Max.y); break;
		}
	}
}

TEST(PopoverShowsItsScrollbar)
{
	PopoverTester popover({8, 8, 372, 232}, PopoverEdge::Left, {4, 100}, PopoverHint::Bottom, 500);
	test::ImGuiTester tester([&popover] { popover.Render(); });
	tester.Frame();
	CHECK(popover.hasScrollbar);
	// Its grab is at the top, as long as nobody scrolls. The frame is drawn after ImGui's scrollbar, but not over it.
	const ImVec2 track(popover.frame.Max.x - ImGui::GetStyle().ScrollbarSize / 2, 0);
	CHECK_EQUAL(tester.ColorAt({track.x, popover.frame.Min.y + 20}), ImGui::GetColorU32(ImGuiCol_ScrollbarGrab));
	CHECK_EQUAL(tester.ColorAt({track.x, popover.frame.Max.y - 20}), bevel::GetStyle().colors.popoverBg);
	CHECK_EQUAL(tester.ColorAt({popover.frame.Min.x + 20, popover.frame.Min.y + 20}),
		bevel::GetStyle().colors.popoverBg);
}

TEST(PopoverGrowsWithItsContent)
{
	PopoverTester popover({0, 0, 400, 300}, PopoverEdge::Bottom, {200, 320}, PopoverHint::Centre, 100);
	test::ImGuiTester tester([&popover] { popover.Render(); });
	tester.Frame();
	CHECK_EQUAL(popover.frame.Min.y, 200.0f);
	popover.height = 150;
	tester.Frame();
	tester.Frame();
	CHECK_EQUAL(popover.frame.Min.y, 150.0f);
	CHECK_EQUAL(popover.frame.Max.y, 300.0f);
	CHECK(!popover.hasScrollbar);
}

TEST(PopoverIsNeverShownInTheWrongPlace)
{
	PopoverTester popover({0, 0, 400, 300}, PopoverEdge::Bottom, {200, 320}, PopoverHint::Centre, 100);
	test::ImGuiTester tester([&popover] { popover.Render(); });
	// Twice, the second time with another size
	for (const float height : {100.0f, 220.0f})
	{
		popover.height = height;
		popover.shouldOpen = true;
		int shownCount = 0;
		for (int frame = 0; frame < 5; ++frame)
		{
			tester.Frame();
			shownCount += popover.isShown ? 1 : 0;
			CHECK(!popover.isShown || popover.frame.Min.y == 300 - height);
		}
		CHECK(shownCount >= 3);
		tester.Key(ImGuiKey_Escape);
		CHECK(!popover.isOpen);
		popover.isShown = false;
	}
}

TEST(EscCancelsATextFieldBeforeItClosesThePopover)
{
	PopoverTester popover({0, 0, 400, 300}, PopoverEdge::Top, {200, 0}, PopoverHint::Centre, 100);
	popover.hasTextField = true;
	test::ImGuiTester tester([&popover] { popover.Render(); });
	tester.Frame();
	tester.Click(ImVec2(popover.frame.GetCenter().x, 100));
	CHECK(ImGui::IsAnyItemActive());
	tester.Key(ImGuiKey_Escape);
	CHECK(popover.isOpen);
	CHECK(!ImGui::IsAnyItemActive());
	tester.Key(ImGuiKey_Escape);
	CHECK(!popover.isOpen);
	// So does a click outside
	popover.shouldOpen = true;
	tester.Frame();
	tester.Frame();
	CHECK(popover.isOpen);
	tester.Click(ImVec2(600, 500));
	CHECK(!popover.isOpen);
}

TEST(PopoverRowsReachFromEdgeToEdge)
{
	Popover popover("popover", kWidth);
	ImRect frame;
	std::array<ImRect, 3> rows;
	int clicked = -1;
	int hovered = -1;
	bool shouldOpen = true;
	test::ImGuiTester tester([&]
	{
		if (std::exchange(shouldOpen, false))
			popover.Open();
		if (!popover.Begin({0, 0, 400, 300}, PopoverEdge::Top, {200, 0}, PopoverHint::Centre))
			return;
		frame = ImGui::GetCurrentWindow()->Rect();
		hovered = -1;
		for (int index = 0; index < 3; ++index)
		{
			const bevel::PopoverRow row =
				Popover::ListRow(std::to_string(index).c_str(), 22, index == 0, index != 2);
			rows[static_cast<size_t>(index)] = row.rect;
			if (row.isClicked)
				clicked = index;
			if (ImGui::IsItemHovered())
				hovered = index;
		}
		popover.End();
	});
	tester.Frame();
	CHECK_EQUAL(rows[0].Min.x, frame.Min.x + 14);
	CHECK_EQUAL(rows[0].Max.x, frame.Max.x - 14);
	CHECK_EQUAL(rows[0].GetHeight(), 22.0f);
	CHECK_EQUAL(rows[1].Min.y, rows[0].Max.y);
	tester.Click(ImVec2(frame.Min.x + 4, rows[1].GetCenter().y));
	CHECK_EQUAL(clicked, 1);
	tester.Click(ImVec2(frame.Max.x - 4, rows[0].GetCenter().y));
	CHECK_EQUAL(clicked, 0);
	tester.Click(ImVec2(frame.Max.x - 2, rows[1].GetCenter().y));
	CHECK_EQUAL(clicked, 0);
	// Greyed out, but it can still have a tooltip
	tester.Click(rows[2].GetCenter());
	CHECK_EQUAL(clicked, 0);
	CHECK_EQUAL(hovered, 2);
}

// A dialog in the middle of an area, and a button behind it
TEST(PopoverAsADialogCoversEverything)
{
	Popover dialog("dialog", kWidth);
	const ImRect area(100, 50, 900, 650);
	bool shouldOpen = false;
	bool shouldClose = false;
	ImRect frame;
	int clicksBehind = 0;
	int clicksInside = 0;
	test::ImGuiTester gui([&]
	{
		ImGui::SetCursorScreenPos(ImVec2(0, 0));
		clicksBehind += ImGui::InvisibleButton("behind", ImVec2(1000, 700));
		if (std::exchange(shouldOpen, false))
			dialog.Open();
		if (!dialog.BeginDialog(area))
			return;
		frame = ImGui::GetCurrentWindow()->Rect();
		clicksInside += ImGui::InvisibleButton("inside", ImVec2(50, 50));
		if (shouldClose)
			ImGui::CloseCurrentPopup();
		dialog.End();
	});
	bevel::ApplyImGuiColors(bevel::GetStyle().colors, bevel::GetStyle().isLight);
	gui.Click({500, 350});
	CHECK_EQUAL(clicksBehind, 1);
	CHECK(!dialog.IsOpen());

	shouldOpen = true;
	gui.Frame();
	gui.Frame();
	gui.Frame();
	CHECK(dialog.IsOpen());
	CHECK_EQUAL(frame.GetWidth(), kWidth);
	CHECK_NEAR(frame.GetCenter().x, area.GetCenter().x, 1);
	CHECK_NEAR(frame.GetCenter().y, area.GetCenter().y, 1);
	// What is behind it is dimmed, and can't be clicked
	for (int i = 0; i < 30; ++i)
		gui.Frame();
	const ImU32 veil = (bevel::GetStyle().colors.background & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 153);
	const ImRect dimmed = test::ImGuiTester::Extent(veil);
	CHECK(dimmed.Contains(ImRect(0, 0, 1000, 700)));
	gui.Click({20, 20});
	gui.Key(ImGuiKey_Escape);
	CHECK(dialog.IsOpen());
	CHECK_EQUAL(clicksBehind, 1);
	gui.Click(frame.Min + ImVec2(30, 30));
	CHECK_EQUAL(clicksInside, 1);

	shouldClose = true;
	gui.Frame();
	gui.Frame();
	CHECK(!dialog.IsOpen());
	gui.Click({20, 20});
	CHECK_EQUAL(clicksBehind, 2);
}
