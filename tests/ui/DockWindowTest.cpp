// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/DockWindow.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Style.hpp>

struct DockWindowTester
{
	ImVec2 Chevron() const { return origin + ImVec2(15, 15); }

	bevel::DockWindow window{"window", {{"A"}, {"B"}}};
	bool isOpen = true;
	bevel::DockWindow::SummaryTone tone = bevel::DockWindow::SummaryTone::Muted;
	uint32_t warningMask = 0;
	bool hasContent = false;
	int clickedKey = -1;
	ImVec2 origin;
	float height = 0;
	test::ImGuiTester gui{[this]
	{
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
		ImGui::BeginChild("column", ImVec2(300, 400));
		origin = ImGui::GetCursorScreenPos();
		hasContent = window.Begin("TITLE", "its summary", isOpen, 0, false, tone, warningMask);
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
	CHECK_EQUAL(tester.height, 32); // only the header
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

TEST(DockWindowKeysComeAndGo)
{
	DockWindowTester tester;
	const auto keyWidth = [&tester](size_t index) { return tester.window.KeyRect(index).GetWidth(); };
	const float labelWidth = keyWidth(0);
	// An icon key is square, also with a label, which only names it. An icon before a label makes the key wider.
	tester.window.SetHeaderKeys({
		{.label = "A", .icon = bevel::icons::DrawCog},
		{.label = "A", .leadingIcon = bevel::icons::DrawRecord},
		{.label = "A"},
	});
	tester.gui.Frame();
	CHECK_EQUAL(keyWidth(0), tester.window.KeyRect(0).GetHeight());
	CHECK(keyWidth(1) > labelWidth + 8);
	CHECK_EQUAL(keyWidth(2), labelWidth);
	tester.gui.Click(tester.window.KeyRect(2).GetCenter());
	CHECK_EQUAL(tester.clickedKey, 2);

	// Without keys, the header has none
	tester.window.SetHeaderKeys({});
	tester.gui.Frame();
	tester.gui.Click(tester.origin + ImVec2(290, 15));
	CHECK_EQUAL(tester.window.ClickedKey(), -1);
	CHECK(tester.isOpen);
}

TEST(DockWindowSummaryCanTellNews)
{
	using Tone = bevel::DockWindow::SummaryTone;
	DockWindowTester tester;
	tester.isOpen = false;
	tester.warningMask = 0b10;
	// Right of the title
	const ImRect summary(tester.origin + ImVec2(55, 0), tester.origin + ImVec2(250, 30));
	const bevel::Palette& colors = bevel::GetStyle().colors;
	struct Case
	{
		Tone tone;
		ImU32 color;
	};
	for (const Case& expected : {Case{Tone::Muted, colors.mutedText}, Case{Tone::Accent, colors.accentText},
			 Case{Tone::Warning, colors.warn}})
	{
		tester.tone = expected.tone;
		tester.gui.Frame();
		CHECK(test::ImGuiTester::Extent(expected.color, summary).GetWidth() > 40);
		// The second key's content is amber
		const ImRect key = tester.window.KeyRect(1);
		CHECK(test::ImGuiTester::Extent(colors.warn, key).GetWidth() > 2);
		CHECK(test::ImGuiTester::Extent(colors.warn, tester.window.KeyRect(0)).GetWidth() < 0);
	}

	// Open, the window shows news, but no summary of its content
	tester.isOpen = true;
	for (const Case& expected : {Case{Tone::Accent, colors.accentText}, Case{Tone::Warning, colors.warn}})
	{
		tester.tone = expected.tone;
		tester.gui.Frame();
		CHECK(tester.hasContent);
		CHECK(test::ImGuiTester::Extent(expected.color, summary).GetWidth() > 40);
	}
	CHECK(tester.gui.ReadText().contains("its summary"));
	tester.tone = Tone::Muted;
	tester.gui.Frame();
	CHECK(!tester.gui.ReadText().contains("its summary"));
}
