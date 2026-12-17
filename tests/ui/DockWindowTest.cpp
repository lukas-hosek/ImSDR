// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/DockWindow.hpp>
#include <imgui_bevel/Form.hpp>

struct DockWindowTester
{
	ImVec2 Chevron() const { return origin + ImVec2(15, 15); }

	bevel::DockWindow window{"window", {{"A"}, {"B"}}};
	bool isOpen = true;
	bool hasContent = false;
	int clickedKey = -1;
	ImVec2 origin;
	float height = 0;
	test::ImGuiTester gui{[this]
	{
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
		ImGui::BeginChild("column", ImVec2(300, 400));
		origin = ImGui::GetCursorScreenPos();
		hasContent = window.Begin("TITLE", "its summary", isOpen);
		if (hasContent)
		{
			for (int row = 0; row < 5; ++row)
				bevel::Form::TextRow("Label", "Content", 84);
		}
		window.End();
		height = ImGui::GetCursorScreenPos().y - origin.y;
		if (window.ClickedKey() >= 0)
			clickedKey = window.ClickedKey();
		ImGui::EndChild();
		ImGui::PopStyleVar();
	}};
};

TEST(DockWindowFoldsItsContentAway)
{
	DockWindowTester tester;
	CHECK(tester.hasContent);
	const float openHeight = tester.height;
	CHECK(openHeight > 130);
	CHECK(!tester.gui.ReadText().contains("its summary"));

	tester.gui.Click(tester.Chevron());
	CHECK(!tester.isOpen);
	CHECK(!tester.hasContent);
	CHECK_EQUAL(tester.height, 30); // only the header
	CHECK(tester.gui.ReadText().contains("its summary"));

	tester.gui.Click(tester.Chevron());
	CHECK(tester.isOpen);
	CHECK(tester.hasContent);
	CHECK_EQUAL(tester.height, openHeight);
}

TEST(DockWindowTellsWhichHeaderKeyWasClicked)
{
	DockWindowTester tester;
	for (int key = 0; key < 2; ++key)
	{
		const ImRect rect = tester.window.KeyRect(static_cast<size_t>(key));
		CHECK(rect.Max.x <= tester.origin.x + 300);
		CHECK(rect.Min.x > tester.origin.x + 150);
		CHECK(rect.Min.y > tester.origin.y && rect.Max.y < tester.origin.y + 30);
		tester.gui.Click(rect.GetCenter());
		CHECK_EQUAL(tester.clickedKey, key);
		// For one frame only
		CHECK_EQUAL(tester.window.ClickedKey(), -1);
	}
	CHECK(tester.isOpen);
	// Beside the chevron, the header does nothing
	tester.gui.Click(tester.origin + ImVec2(60, 15));
	CHECK(tester.isOpen);
}
