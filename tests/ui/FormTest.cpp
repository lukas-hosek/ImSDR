// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/StopSlider.hpp>

constexpr float kFormLabelColumn = 84;

// A slider with a key at the end of its row, one without, and a row of keys, in a window as wide as the test wants
struct FormTester
{
	// The ends of the window, and the column in which the controls begin
	float Right() const { return left + width; }
	float Column() const { return left + std::round(kFormLabelColumn * scale); }

	float width = 320;
	float scale = 1;
	const char* keysLabel = "Keys";
	bool isAutomatic = false;
	uint32_t disabledMask = 0;

	float left = 0;
	ImRect firstSlider;
	ImRect secondSlider;
	ImRect endKey; // with its trough
	ImRect keys;
	float keysLabelEnd = 0;
	int stop = 1;
	int clickedKey = -1;

	bevel::StopSlider slider{"slider"};
	bevel::StopSlider otherSlider{"other slider"};
	bevel::KeyGroup automaticKey{"automatic", {{"Auto"}}};
	bevel::KeyGroup wideKeys{"wide keys", {{"Sensitive"}, {"Linear"}, {"Manual"}}};
	test::ImGuiTester gui{[this]
	{
		ImGui::GetStyle().FontScaleDpi = scale;
		// Without its padding, the child is as wide as its content
		ImGui::BeginChild("form", ImVec2(width, 300));
		bevel::Form::PushStyle();
		left = ImGui::GetCursorScreenPos().x;

		bevel::Form::Row("First", kFormLabelColumn, automaticKey);
		(void)slider.Render(stop, 3, "text");
		firstSlider = LastItem();
		if (bevel::Form::KeysAtEnd(automaticKey, isAutomatic ? 1u : 0u, disabledMask) == 0)
			isAutomatic = !isAutomatic;
		endKey = LastTrough(automaticKey, 0);

		bevel::Form::Row("Second", kFormLabelColumn, automaticKey);
		(void)otherSlider.Render(stop, 3, "text");
		secondSlider = LastItem();

		keysLabelEnd = left + ImGui::CalcTextSize(keysLabel).x;
		const int clicked = bevel::Form::KeyRow(keysLabel, wideKeys, 1, kFormLabelColumn, disabledMask);
		if (clicked >= 0)
			clickedKey = clicked;
		keys = LastTrough(wideKeys, 2);
		bevel::Form::PopStyle();
		ImGui::EndChild();
	}};

private:
	static ImRect LastItem() { return {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}; }

	// Around all keys: the trough is wider than them by its padding
	ImRect LastTrough(const bevel::KeyGroup& group, size_t lastKey) const
	{
		ImRect trough(group.KeyRect(0).Min, group.KeyRect(lastKey).Max);
		trough.Expand(std::round(2 * scale));
		return trough;
	}
};

TEST(FormRowHasKeysAtItsRightEnd)
{
	FormTester tester;
	for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f})
	{
		for (const float width : {250.0f, 320.0f, 481.0f})
		{
			tester.scale = scale;
			tester.width = std::round(width * scale);
			tester.gui.Frame();
			tester.gui.Frame();
			CHECK_EQUAL(tester.endKey.Max.x, tester.Right());
			CHECK_EQUAL(tester.endKey.Min.x - tester.firstSlider.Max.x, std::round(6 * scale));
			CHECK_EQUAL(tester.firstSlider.Min.x, tester.Column());
			// The key and the slider are level with each other, but for the pixel that the key is taller
			CHECK_EQUAL(tester.endKey.Min.y, tester.firstSlider.Min.y);
			// The row without a key looks the same
			CHECK_EQUAL(tester.secondSlider.Min.x, tester.firstSlider.Min.x);
			CHECK_EQUAL(tester.secondSlider.Max.x, tester.firstSlider.Max.x);
			const float spacing = std::round(6 * scale);
			CHECK_EQUAL(tester.secondSlider.Min.y - tester.firstSlider.Min.y, tester.endKey.GetHeight() + spacing);
			CHECK_EQUAL(tester.keys.Min.y - tester.secondSlider.Min.y, tester.endKey.GetHeight() + spacing);
		}
	}
}

TEST(FormKeysAtTheEndCanBeClicked)
{
	FormTester tester;
	tester.gui.Click(tester.endKey.GetCenter());
	CHECK(tester.isAutomatic);
	CHECK_EQUAL(tester.stop, 1);
	tester.gui.Click(tester.endKey.GetCenter());
	CHECK(!tester.isAutomatic);
	// The slider's end is still its own
	tester.gui.Click({tester.firstSlider.Max.x - 3, tester.firstSlider.GetCenter().y});
	CHECK_EQUAL(tester.stop, 2);
	CHECK(!tester.isAutomatic);

	tester.disabledMask = 1;
	tester.gui.Click(tester.endKey.GetCenter());
	CHECK(!tester.isAutomatic);
}

TEST(FormKeysMoveLeftWhereTheRowIsTooShort)
{
	FormTester tester;
	const auto show = [&tester](float width)
	{
		tester.width = width;
		tester.gui.Frame();
		tester.gui.Frame();
	};
	const float keysWidth = tester.keys.GetWidth();
	// They just fit, or reach a little into the window's padding
	for (const float missing : {0.0f, 4.0f})
	{
		show(kFormLabelColumn + keysWidth - missing);
		CHECK_EQUAL(tester.keys.Min.x, tester.Column());
		CHECK_EQUAL(tester.keys.Max.x, tester.Right() + missing);
	}
	// Then they follow the window's edge
	for (const float missing : {5.0f, 10.0f, 30.0f})
	{
		show(kFormLabelColumn + keysWidth - missing);
		CHECK_EQUAL(tester.keys.Min.x, tester.Column() - missing);
		CHECK_EQUAL(tester.keys.Max.x, tester.Right());
	}
	tester.gui.Click({tester.Right() - 10, tester.keys.GetCenter().y});
	CHECK_EQUAL(tester.clickedKey, 2);

	// But never onto the label
	show(150);
	const float closest = tester.keys.Min.x;
	CHECK(closest > tester.keysLabelEnd + 7 && closest < tester.keysLabelEnd + 9);
	show(100);
	CHECK_EQUAL(tester.keys.Min.x, closest);
	// A label that is longer than its column doesn't push them right
	tester.keysLabel = "A label without room";
	show(150);
	CHECK_EQUAL(tester.keys.Min.x, tester.Column());
	// Without a label they have the whole width
	tester.keysLabel = "";
	show(150);
	CHECK_EQUAL(tester.keys.Min.x, tester.left);
}
