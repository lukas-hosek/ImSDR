// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/ScrollBar.hpp>

struct ScrollBarTester
{
	static constexpr ImVec2 kOrigin = {100, 100};
	static constexpr float kLength = 402; // 400 between the trough's edges

	explicit ScrollBarTester(bevel::ScrollAxis axis) : axis(axis) {}

	// Along the bar from the start of the thumb's track, in the middle of the bar
	ImVec2 At(float along) const
	{
		const ImVec2 start = kOrigin + ImVec2(1, 1);
		const float across = bevel::ScrollBar::Thickness() / 2 - 1;
		return start + (axis == bevel::ScrollAxis::Horizontal ? ImVec2(along, across) : ImVec2(across, along));
	}

	// The faces of keys and wells differ in every look
	bool IsThumbAt(float along) const
	{
		return test::ImGuiTester::ColorAt(At(along)) != bevel::GetStyle().colors.wellFill;
	}

	const bevel::ScrollAxis axis;
	double position = 0;
	double visible = 1e6;
	double total = 4e6;
	int changes = 0;
	ImVec2 size;
	bevel::ScrollBar bar{"bar", axis};
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorScreenPos(kOrigin);
		if (bar.Render(position, visible, total, kLength))
			++changes;
		size = ImGui::GetItemRectSize();
	}};
};

TEST(ScrollBarThumbStandsForTheVisiblePart)
{
	for (const bevel::ScrollAxis axis : {bevel::ScrollAxis::Horizontal, bevel::ScrollAxis::Vertical})
	{
		ScrollBarTester tester(axis);
		const bool isVertical = axis == bevel::ScrollAxis::Vertical;
		CHECK_EQUAL(isVertical ? tester.size.y : tester.size.x, ScrollBarTester::kLength);
		CHECK_EQUAL(isVertical ? tester.size.x : tester.size.y, bevel::ScrollBar::Thickness());
		// A quarter, from a quarter of the length on
		tester.position = 1e6;
		tester.gui.Frame();
		CHECK(!tester.IsThumbAt(95));
		CHECK(tester.IsThumbAt(105));
		CHECK(tester.IsThumbAt(195));
		CHECK(!tester.IsThumbAt(205));
		// Everything, also where nothing is there at all
		for (const double total : {1e6, 0.0})
		{
			tester.position = 0;
			tester.visible = total;
			tester.total = total;
			tester.gui.Frame();
			CHECK(tester.IsThumbAt(5));
			CHECK(tester.IsThumbAt(395));
			tester.gui.MoveTo(tester.At(200));
			tester.gui.Press();
			tester.gui.MoveTo(tester.At(300));
			tester.gui.Release();
			CHECK_EQUAL(tester.position, 0);
		}
		CHECK_EQUAL(tester.changes, 0);
	}
}

TEST(ScrollBarFollowsTheMouse)
{
	for (const bevel::ScrollAxis axis : {bevel::ScrollAxis::Horizontal, bevel::ScrollAxis::Vertical})
	{
		ScrollBarTester tester(axis);
		tester.position = 1e6 + 0.123;
		// Holding the thumb moves nothing, not even by a rounding error
		tester.gui.MoveTo(tester.At(110));
		tester.gui.Press();
		tester.gui.Frame();
		CHECK_EQUAL(tester.position, 1e6 + 0.123);
		CHECK_EQUAL(tester.changes, 0);
		tester.gui.MoveTo(tester.At(160));
		CHECK_NEAR(tester.position, 1.5e6, 10);
		// Past the end and back: the thumb waits for the mouse
		tester.gui.MoveTo(tester.At(700));
		CHECK_EQUAL(tester.position, 3e6);
		tester.gui.MoveTo(tester.At(350));
		CHECK_EQUAL(tester.position, 3e6);
		tester.gui.MoveTo(tester.At(300));
		CHECK_NEAR(tester.position, 2.9e6, 10);
		tester.gui.MoveTo(tester.At(-50));
		CHECK_EQUAL(tester.position, 0);
		tester.gui.Release();
		tester.gui.MoveTo(tester.At(200));
		CHECK_EQUAL(tester.position, 0);

		// Beside the thumb: its middle comes there, and can be dragged on at once
		tester.gui.Press();
		CHECK_NEAR(tester.position, 1.5e6, 10);
		tester.gui.MoveTo(tester.At(210));
		CHECK_NEAR(tester.position, 1.6e6, 10);
		tester.gui.Release();
	}
}

TEST(ScrollBarThumbNeverGetsTooShortToGrab)
{
	ScrollBarTester tester(bevel::ScrollAxis::Horizontal);
	tester.visible = 1e3; // a tenth of a pixel
	tester.gui.Frame();
	CHECK(tester.IsThumbAt(18));
	CHECK(!tester.IsThumbAt(22));
	// Both ends can still be reached
	tester.gui.MoveTo(tester.At(10));
	tester.gui.Press();
	tester.gui.MoveTo(tester.At(390));
	tester.gui.Release();
	CHECK_EQUAL(tester.position, tester.total - tester.visible);
	CHECK(!tester.IsThumbAt(378));
	CHECK(tester.IsThumbAt(382));
}
