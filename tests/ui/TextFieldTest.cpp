// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/TextField.hpp>

constexpr float kTextFieldColumn = 84;
constexpr float kTextFieldKeyGap = 2;

// A field with a key that is level with it, as for a path and its dialog
struct TextFieldTester
{
	explicit TextFieldTester(size_t maxLength) : field("field", maxLength) { gui.Frame(); }

	bevel::TextField field;
	bevel::KeyGroup key{"key", {{.label = "More", .icon = bevel::icons::DrawEllipsis}}};
	std::string text;
	float scale = 1;
	float right = 0;
	int clickCount = 0;
	ImRect fieldRect;
	ImRect keyRect; // with its trough
	test::ImGuiTester gui{[this]
	{
		ImGui::GetStyle().FontScaleDpi = scale;
		ImGui::BeginChild("form", ImVec2(std::round(300 * scale), 200));
		right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
		key.SetHeight(bevel::Bevel::FieldHeight());
		bevel::Form::Row("Path", kTextFieldColumn, key, kTextFieldKeyGap);
		field.Render(text);
		fieldRect = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
		if (bevel::Form::KeysAtEnd(key, 0, 0, kTextFieldKeyGap) == 0)
			++clickCount;
		keyRect = key.KeyRect(0);
		// The trough is wider than its keys by its padding
		keyRect.Expand(std::round(2 * scale));
		ImGui::EndChild();
	}};
};

TEST(TextFieldTakesItsMaxLength)
{
	TextFieldTester tester(200);
	const std::string path = "/" + std::string(149, 'x');
	tester.text = path;
	tester.gui.Frame();
	CHECK_EQUAL(tester.text, path);
	tester.gui.Click(tester.fieldRect.GetCenter());
	tester.gui.Key(ImGuiKey_End);
	tester.gui.Type("/end");
	CHECK_EQUAL(tester.text, path + "/end");
	tester.gui.Type(std::string(100, 'y').c_str());
	CHECK_EQUAL(tester.text.size(), 200u);
}

TEST(TextFieldIsForANameByDefault)
{
	TextFieldTester tester(bevel::TextField::kDefaultMaxLength);
	tester.gui.Click(tester.fieldRect.GetCenter());
	tester.gui.Type(std::string(100, 'x').c_str());
	CHECK_EQUAL(tester.text, std::string(63, 'x'));
}

TEST(KeyAtTheEndCanBeLevelWithTheField)
{
	TextFieldTester tester(63);
	for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f})
	{
		tester.scale = scale;
		tester.gui.Frame();
		tester.gui.Frame();
		CHECK_EQUAL(tester.keyRect.Min.y, tester.fieldRect.Min.y);
		CHECK_EQUAL(tester.keyRect.Max.y, tester.fieldRect.Max.y);
		CHECK_EQUAL(tester.keyRect.Min.x - tester.fieldRect.Max.x, std::round(kTextFieldKeyGap * scale));
		CHECK_EQUAL(tester.keyRect.Max.x, tester.right);
	}
	tester.gui.Click(tester.keyRect.GetCenter());
	CHECK_EQUAL(tester.clickCount, 1);
}
