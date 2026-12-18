// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/Paragraph.hpp>

// JetBrains Mono, in em squares, which is what a font size counts in CSS and so on the design's plates
constexpr float kAdvance = 0.6f;
constexpr float kAscent = 1.02f;
constexpr float kDescent = 0.3f;
constexpr float kCapitalHeight = 0.73f;

// Draws nothing but what the test asks for
struct TextSizeTester
{
	static float Advance(float size) { return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, "0").x; }

	std::function<void()> measure = [] {};
	test::ImGuiTester gui{[this] { measure(); }};
};

// If this fails, sizes copied from a plate no longer look as they do there
TEST(TextIsAsLargeAsOnTheDesignsPlates)
{
	TextSizeTester tester;
	const bevel::Fonts& fonts = bevel::GetStyle().fonts;
	int measuredCount = 0;
	// Of a normal display, one that is scaled by the size of its text, and a HiDPI one
	for (const float scale : {1.0f, 1.604f, 2.0f})
	{
		ImGui::GetStyle().FontScaleDpi = scale;
		for (ImFont* const font : {fonts.regular, fonts.semiBold, fonts.italic})
		{
			for (const float size : {10.0f, 11.0f, 12.0f, 13.0f, 15.0f, 17.0f})
			{
				tester.measure = [font, size, scale, &measuredCount]
				{
					ImGui::PushFont(font, size);
					// ImGui draws text in whole sizes only
					const float shownSize = ImGui::GetFontSize();
					CHECK_NEAR(shownSize, size * scale, 0.5);
					CHECK_NEAR(TextSizeTester::Advance(shownSize), kAdvance * shownSize, 0.01);
					// A line is as tall as the size, and the letters reach out of it equally above and below
					CHECK_EQUAL(ImGui::GetTextLineHeight(), shownSize);
					const float baseline = shownSize * (1 + kAscent - kDescent) / 2;
					ImFontBaked* const baked = ImGui::GetFontBaked();
					CHECK_NEAR(baked->Ascent, baseline, 0.5);
					const ImFontGlyph* const capital = baked->FindGlyph('H');
					CHECK_NEAR(capital->Y1, baseline, 1);
					CHECK_NEAR(capital->Y1 - capital->Y0, kCapitalHeight * shownSize, 1.5);
					ImGui::PopFont();
					++measuredCount;
				};
				tester.gui.Frame();
			}
		}
	}
	CHECK_EQUAL(measuredCount, 3 * 3 * 6);
}

TEST(ParagraphHasTheLineHeightOfTheDesign)
{
	TextSizeTester tester;
	tester.measure = []
	{
		ImGui::PushFont(nullptr, 11);
		// 11 px at a line height of 1.4
		CHECK_EQUAL(bevel::ParagraphSize("one").y, 15.0f);
		CHECK_EQUAL(bevel::ParagraphSize("one\ntwo").y, 30.0f);
		// Breaks where the third word would pass the width, and takes the space with it
		const float width = ImGui::CalcTextSize("one two").x;
		CHECK_EQUAL(bevel::ParagraphSize("one two three", width + 1).y, 30.0f);
		CHECK_EQUAL(bevel::ParagraphSize("one two three", width + 1).x, width);

		const ImVec2 start = ImGui::GetCursorScreenPos();
		bevel::Paragraph("one two three", width + 1);
		CHECK_EQUAL(ImGui::GetItemRectSize().y, 30.0f);
		CHECK_EQUAL(ImGui::GetItemRectMin().y, start.y);
		ImGui::PopFont();
	};
	tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("one two three"));
}

TEST(TooltipHasTheSameSizeEverywhere)
{
	TextSizeTester tester;
	const auto tooltipWidth = [&tester](float fontSize)
	{
		tester.measure = [fontSize]
		{
			ImGui::PushFont(nullptr, fontSize);
			bevel::Tooltip("What the key does");
			ImGui::PopFont();
		};
		tester.gui.Frame();
		tester.gui.Frame();
		for (const ImGuiWindow* const window : ImGui::GetCurrentContext()->Windows)
		{
			if (window->Active && (window->Flags & ImGuiWindowFlags_Tooltip) != 0)
				return window->Size.x;
		}
		return 0.0f;
	};
	CHECK(tooltipWidth(17) > 17 * kAdvance * bevel::GetStyle().fonts.smallSize);
	CHECK_EQUAL(tooltipWidth(17), tooltipWidth(10));
}
