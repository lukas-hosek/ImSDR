// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/ComboBox.hpp>
#include <vector>

using test::ImGuiTester;

constexpr ImU32 kRed = IM_COL32(255, 0, 0, 255);
constexpr ImU32 kGreen = IM_COL32(0, 255, 0, 255);
constexpr ImU32 kBlue = IM_COL32(0, 0, 255, 255);

struct ComboBoxTester
{
	bevel::ComboBox combo{"combo"};
	std::vector<bevel::ComboOption> options = {
		{.label = "Plain"},
		{.label = "Colours", .swatch = {kRed, kGreen, kBlue}},
	};
	int selected = 1;
	ImGuiTester gui{[this]
	{
		ImGui::SetNextItemWidth(200);
		const int picked = combo.Render(options[static_cast<size_t>(selected)].label, selected, options);
		if (picked >= 0)
			selected = picked;
	}};
};

TEST(ComboBoxShowsTheColoursOfAnOption)
{
	ComboBoxTester tester;
	// In the field, before the label: the colours one after the other, from the text's padding on
	const float middle = 8 + bevel::Bevel::FieldHeight() / 2;
	CHECK(ImGuiTester::ColorAt({8 + 8 + 4, middle}) == kRed);
	CHECK(ImGuiTester::ColorAt({8 + 8 + 30, middle}) == kGreen);
	const ImRect field = ImGuiTester::Extent(kRed);
	CHECK(field.Max.y < 8 + bevel::Bevel::FieldHeight());

	// The list shows them too
	tester.gui.Click({100, middle});
	CHECK(ImGuiTester::Extent(kRed).Max.y > 8 + bevel::Bevel::FieldHeight());
	// An option without them has none in the field
	const std::vector<ImVec2> rows = tester.gui.FindControls({100, middle + 12}, {100, 200});
	CHECK_EQUAL(rows.size(), 2u);
	tester.gui.Click(rows.front());
	CHECK_EQUAL(tester.selected, 0);
	CHECK(ImGuiTester::ColorAt({8 + 8 + 4, middle}) != kRed);
}
