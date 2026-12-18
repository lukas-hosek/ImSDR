// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <array>
#include <format>
#include <imgui_bevel/DockWindow.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Rail.hpp>
#include <imgui_bevel/SidePanel.hpp>
#include <string>

struct SidePanelTester
{
	static constexpr ImVec2 kOrigin = {10, 10};
	static constexpr float kWidth = 300;

	ImVec2 FoldKey() const { return kOrigin + ImVec2(kWidth - 16, 12); }
	ImVec2 AddKey() const { return kOrigin + ImVec2(kWidth - 16, 12 + 32); }
	// The chevron of a window's header
	ImVec2 Chevron(size_t index) const { return windowTops[index] + ImVec2(15, 15); }
	ImVec2 Scrollbar(float y) const { return kOrigin + ImVec2(kWidth - 6, y); }

	bevel::SidePanel panel{"panel"};
	std::array<bevel::DockWindow, 3> windows{
		bevel::DockWindow("first", {{"A"}}), bevel::DockWindow("second", {{"A"}}), bevel::DockWindow("third", {{"A"}})};
	std::array<bool, 3> isOpen{true, true, true};
	std::array<ImVec2, 3> windowTops;
	std::array<float, 3> windowBottoms{};
	bevel::KeyGroup addKey{"add", {{.label = {}, .icon = bevel::icons::DrawPlus}}};
	bool isFolded = false;
	float height = 800;
	bool isLastAtBottom = false;
	int addClicks = 0;
	float right = 0;
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorScreenPos(kOrigin);
		if (panel.Begin("PANEL", ImVec2(kWidth, height), isFolded))
		{
			if (panel.Section("WINDOWS", addKey) == 0)
				++addClicks;
			for (size_t index = 0; index < windows.size(); ++index)
			{
				if (isLastAtBottom && index + 1 == windows.size())
					panel.AlignRestToBottom();
				windowTops[index] = ImGui::GetCursorScreenPos();
				if (windows[index].Begin(std::format("WINDOW {}", index).c_str(), "summary", isOpen[index]))
				{
					for (int row = 0; row < 5; ++row)
						bevel::Form::TextRow("Label", std::format("Row {} {}", index, row).c_str(), 84);
				}
				windows[index].End();
				windowBottoms[index] = ImGui::GetItemRectMax().y;
			}
		}
		panel.End();
		right = ImGui::GetItemRectMax().x;
	}};
};

TEST(SidePanelHasKeysInItsHeadings)
{
	SidePanelTester tester;
	// The keys stand a little inside the right edge
	const ImVec2 right = SidePanelTester::kOrigin + ImVec2(SidePanelTester::kWidth, 12);
	CHECK(test::ImGuiTester::ColorAt(right - ImVec2(10, 0)) != test::ImGuiTester::ColorAt(right + ImVec2(20, 0)));
	CHECK_EQUAL(test::ImGuiTester::ColorAt(right - ImVec2(3, 0)), test::ImGuiTester::ColorAt(right + ImVec2(20, 0)));
	tester.gui.Click(tester.AddKey());
	CHECK_EQUAL(tester.addClicks, 1);
	CHECK(!tester.isFolded);
	tester.gui.Click(tester.FoldKey());
	CHECK(tester.isFolded);
	CHECK_EQUAL(tester.addClicks, 1);
}

TEST(SidePanelPutsItsWindowsAGapApart)
{
	SidePanelTester tester;
	tester.gui.Frame();
	// Under the heading and the section's heading, each 24 px tall
	CHECK_EQUAL(tester.windowTops[0].y, SidePanelTester::kOrigin.y + 2 * (24 + 8));
	for (size_t index : {0u, 1u})
		tester.gui.Click(tester.Chevron(index));
	CHECK_EQUAL(tester.windowTops[1].y, tester.windowTops[0].y + 30 + 8);
	CHECK_EQUAL(tester.windowTops[2].y, tester.windowTops[1].y + 30 + 8);
}

TEST(SidePanelScrollsWhenItIsOverfull)
{
	SidePanelTester tester;
	const float firstTop = SidePanelTester::kOrigin.y + 2 * (24 + 8);
	const float bottom = SidePanelTester::kOrigin.y + 300;
	const ImU32 background = test::ImGuiTester::ColorAt({500, 250});
	CHECK_EQUAL(tester.right, SidePanelTester::kOrigin.x + SidePanelTester::kWidth);

	tester.height = 300;
	tester.gui.Frame();
	tester.gui.Frame();
	CHECK_EQUAL(tester.windowTops[0].y, firstTop);
	CHECK(tester.windowBottoms[2] > bottom);
	// The scrollbar takes the room at the right edge, and the panel stays as wide
	CHECK(test::ImGuiTester::ColorAt(tester.Scrollbar(150)) != background);
	CHECK_EQUAL(tester.right, SidePanelTester::kOrigin.x + SidePanelTester::kWidth);

	// The wheel over the scrollbar, as far as it goes
	tester.gui.MoveTo(tester.Scrollbar(150));
	tester.gui.Wheel(-20);
	tester.gui.Frame();
	CHECK(tester.windowTops[0].y < firstTop);
	CHECK_EQUAL(tester.windowBottoms[2], bottom);

	// Dragging the thumb, which is at the bottom now, to the top
	tester.gui.MoveTo(tester.Scrollbar(295));
	tester.gui.Press();
	tester.gui.MoveTo(tester.Scrollbar(-200));
	tester.gui.Release();
	tester.gui.Frame();
	CHECK_EQUAL(tester.windowTops[0].y, firstTop);

	// A click beside the thumb brings it there
	tester.gui.Click(tester.Scrollbar(295));
	tester.gui.Frame();
	CHECK_EQUAL(tester.windowBottoms[2], bottom);

	// Once everything fits again, the scrollbar is gone
	for (size_t index : {2u, 1u, 0u})
	{
		tester.gui.Frame();
		tester.gui.Click(tester.Chevron(index));
	}
	tester.gui.Frame();
	CHECK_EQUAL(tester.windowTops[0].y, firstTop);
	CHECK_EQUAL(test::ImGuiTester::ColorAt(tester.Scrollbar(250)), background);
}

TEST(SidePanelHasItsLastWindowAtTheBottom)
{
	SidePanelTester tester;
	tester.height = 680;
	const float bottom = SidePanelTester::kOrigin.y + tester.height;
	const ImU32 background = test::ImGuiTester::ColorAt({500, 250});
	const float height = tester.windowBottoms[2] - tester.windowTops[2].y;
	tester.isLastAtBottom = true;
	tester.gui.Frame();
	tester.gui.Frame();
	CHECK_EQUAL(tester.windowBottoms[2], bottom);
	CHECK_EQUAL(tester.windowBottoms[2] - tester.windowTops[2].y, height);
	const float room = (tester.windowBottoms[1] + tester.windowTops[2].y) / 2;
	CHECK(tester.windowTops[2].y - tester.windowBottoms[1] > 50);
	// It stays there when it is folded and opened. The column has room enough, so no scrollbar flashes meanwhile.
	for (const bool isOpen : {false, true})
	{
		tester.gui.MoveTo(tester.Chevron(2));
		tester.gui.Press();
		tester.gui.Release();
		CHECK_EQUAL(tester.isOpen[2], isOpen);
		for (int frame = 0; frame < 3; ++frame)
		{
			const ImVec2 besideIt = tester.Scrollbar(room - SidePanelTester::kOrigin.y);
			CHECK_EQUAL(test::ImGuiTester::ColorAt(besideIt), background);
			tester.gui.Frame();
		}
		CHECK_EQUAL(tester.windowBottoms[2], bottom);
	}
	CHECK_EQUAL(tester.windowBottoms[2] - tester.windowTops[2].y, height);

	// In a full column it follows the others, and scrolls with them
	tester.height = 300;
	tester.gui.Frame();
	tester.gui.Frame();
	CHECK_EQUAL(tester.windowTops[2].y, tester.windowBottoms[1] + 8);
	tester.gui.MoveTo(tester.Scrollbar(150));
	tester.gui.Wheel(-20);
	tester.gui.Frame();
	CHECK_EQUAL(tester.windowBottoms[2], SidePanelTester::kOrigin.y + 300);
	CHECK_EQUAL(tester.windowTops[2].y, tester.windowBottoms[1] + 8);
}

struct RailTester
{
	static constexpr ImVec2 kOrigin = {10, 10};

	bevel::Rail rail{"rail"};
	bevel::KeyGroup keys{"keys",
		{{.label = {}, .icon = bevel::icons::DrawPlus}, {.label = {}, .icon = bevel::icons::DrawPlus, .badge = "1"},
			{.label = {}, .icon = bevel::icons::DrawPlus, .badge = "2"}}};
	bevel::KeyGroup addKey{"add", {{.label = {}, .icon = bevel::icons::DrawPlus}}};
	bevel::KeyGroup lastKey{"last", {{.label = {}, .icon = bevel::icons::DrawPlus}}};
	bool hasLastKey = false;
	float height = 400;
	bool isFolded = true;
	int clicked = -1;
	int lastClicks = 0;
	int addClicks = 0;
	ImVec2 size;
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorScreenPos(kOrigin);
		rail.Begin(height, isFolded);
		const int key = rail.Keys(keys, 1u << 1);
		if (key >= 0)
			clicked = key;
		if (rail.Keys(addKey) == 0)
			++addClicks;
		if (hasLastKey && rail.KeysAtBottom(lastKey) == 0)
			++lastClicks;
		rail.End();
		size = ImGui::GetItemRectSize();
	}};
};

TEST(RailStacksItsKeys)
{
	RailTester tester;
	tester.keys.SetVertical(true);
	tester.addKey.SetVertical(true);
	tester.gui.Frame();
	CHECK_EQUAL(tester.size.x, bevel::Rail::Width());
	CHECK_EQUAL(tester.size.y, 400);
	// Down its middle: the key that unfolds it, then the others in their order
	const float middle = RailTester::kOrigin.x + bevel::Rail::Width() / 2;
	const std::vector<ImVec2> found = tester.gui.FindControls({middle, 12}, {middle, 400});
	CHECK_EQUAL(found.size(), 5u);
	if (found.size() == 5)
	{
		CHECK(found[1].y - found[0].y > 20);
		// One trough holds the three keys, a little closer together
		CHECK(found[2].y - found[1].y < found[1].y - found[0].y);
		// The badge in the bottom right corner
		const ImVec2 corner(3, 4);
		CHECK(test::ImGuiTester::ColorAt(found[2] + corner) != test::ImGuiTester::ColorAt(found[1] + corner));
		CHECK(test::ImGuiTester::ColorAt(found[3] + corner) != test::ImGuiTester::ColorAt(found[1] + corner));
		tester.gui.Click(found[2]);
		CHECK_EQUAL(tester.clicked, 1);
		tester.gui.Click(found[4]);
		CHECK_EQUAL(tester.addClicks, 1);
		tester.gui.Click(found[0]);
		CHECK(!tester.isFolded);
	}
}

TEST(RailHasAKeyAtTheBottom)
{
	RailTester tester;
	tester.hasLastKey = true;
	for (bevel::KeyGroup* const keys : {&tester.keys, &tester.addKey, &tester.lastKey})
		keys->SetVertical(true);
	tester.gui.Frame();
	const float middle = RailTester::kOrigin.x + bevel::Rail::Width() / 2;
	std::vector<ImVec2> found = tester.gui.FindControls({middle, 12}, {middle, 410});
	CHECK_EQUAL(found.size(), 6u);
	// As far from the bottom as the first key is from the top
	const float bottom = RailTester::kOrigin.y + tester.height;
	CHECK_NEAR(bottom - found.at(5).y, found.at(0).y - RailTester::kOrigin.y, 1);
	tester.gui.Click(found.at(5));
	CHECK_EQUAL(tester.lastClicks, 1);

	// In a rail too short for all of them, the keys never lie on top of each other
	tester.height = 100;
	tester.gui.Frame();
	const float addKeyBottom = tester.addKey.KeyRect(0).Max.y;
	CHECK(tester.lastKey.KeyRect(0).Min.y > addKeyBottom);
}
