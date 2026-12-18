// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/EditableList.hpp>
#include <imgui_bevel/Popover.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using bevel::EditableListAction;

// A popover with a list, and what the list reported
class EditableListTester final
{
public:
	EditableListTester()
		: imgui(
			  [this]
			  {
				  Render();
			  })
	{
	}

	// A popover gets its final place a frame after its content
	void Open()
	{
		_shouldOpen = true;
		for (int frame = 0; frame < 3; ++frame)
			imgui.Frame();
	}

	ImVec2 Row(size_t index) const
	{
		return ImVec2(_list.Min.x + 20, _list.Min.y + kRowHeight * (static_cast<float>(index) + 0.5f));
	}
	ImVec2 Cross(size_t index) const { return ImVec2(_list.Max.x - 8, Row(index).y); }

	// The one that was picked last, -1 without one. Its tint is wider than the list.
	int MarkedRow() const
	{
		return test::ImGuiTester::MarkedRow(ImRect(0, _list.Min.y, 1000, _list.Max.y + 1), kRowHeight);
	}

	// What the user did since the last call. More than one thing shows as a wrong one.
	std::string Did() { return std::exchange(_did, ""); }

	void Rename(size_t index, const char* name)
	{
		// So that an earlier click doesn't count as the first one of the two
		for (int frame = 0; frame < 30; ++frame)
			imgui.Frame();
		imgui.Click(Row(index));
		imgui.Click(Row(index));
		Did();
		imgui.Type(name);
	}

	static constexpr float kRowHeight = 22;

	std::vector<bevel::EditableRow> rows = {
		{.name = "One", .key = "00:01"},
		{.name = "Two", .key = "00:02", .enabled = false, .tooltip = "Not now"},
		{.name = "Three", .key = "00:03"},
	};
	bevel::EditableList list{"list", {.key = 52, .note = 60}};
	bool isOpen = false;

private:
	void Render()
	{
		if (std::exchange(_shouldOpen, false))
			_popover.Open();
		const ImRect area(0, 0, 1000, 600);
		isOpen = _popover.Begin(area, bevel::PopoverEdge::Top, ImVec2(500, 0), bevel::PopoverHint::Centre);
		std::optional<EditableListAction> action;
		if (isOpen)
		{
			const ImVec2 origin = ImGui::GetCursorScreenPos();
			_list = ImRect(origin, origin + ImVec2(ImGui::GetContentRegionAvail().x, 3 * kRowHeight));
			action = list.Render(rows);
			_popover.End();
		}
		else
			action = list.FinishRenaming();
		if (action)
			Note(*action);
	}

	// Makes the change, as an app does
	void Note(const EditableListAction& action)
	{
		const std::string name = rows[action.row].name;
		switch (action.kind)
		{
		case EditableListAction::Kind::Click:
			_did += "click " + name + ";";
			break;
		case EditableListAction::Kind::Rename:
			_did += "rename " + name + " to " + action.name + ";";
			rows[action.row].name = action.name;
			break;
		case EditableListAction::Kind::Remove:
			_did += "remove " + name + ";";
			rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(action.row));
			break;
		}
	}

	bevel::Popover _popover{"popover", 300};
	ImRect _list;
	std::string _did;
	bool _shouldOpen = false;

public:
	// The last one, as it draws already while it is made
	test::ImGuiTester imgui;
};

TEST(EditableListReportsTheRowClicked)
{
	EditableListTester tester;
	tester.Open();
	tester.imgui.Click(tester.Row(2));
	CHECK_EQUAL(tester.Did(), "click Three;");
	// The one that is greyed out says why
	tester.imgui.Click(tester.Row(1));
	CHECK_EQUAL(tester.Did(), "");
	CHECK(tester.imgui.ReadText().find("Not now") != std::string::npos);
}

TEST(EditableListRenamesWithADoubleClick)
{
	EditableListTester tester;
	tester.Open();
	tester.imgui.Click(tester.Row(0));
	tester.imgui.Click(tester.Row(0));
	// The first of the two clicks picks the row, as the list can't know that another follows
	CHECK_EQUAL(tester.Did(), "click One;");
	// All of the old name is selected, so that typing replaces it
	tester.imgui.Type("Uno");
	CHECK_EQUAL(tester.Did(), "");
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Did(), "rename One to Uno;");

	tester.Rename(1, "Dos");
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Did(), "rename Two to Dos;");
}

TEST(EditableListTakesTheNameWhenTheFieldIsLeft)
{
	EditableListTester tester;
	tester.Open();
	tester.Rename(0, "Uno");
	tester.imgui.Click(tester.Row(2));
	CHECK_EQUAL(tester.Did(), "rename One to Uno;click Three;");

	tester.Rename(2, "Tres");
	tester.imgui.Click(ImVec2(900, 650));
	CHECK(!tester.isOpen);
	CHECK_EQUAL(tester.Did(), "rename Three to Tres;");
	tester.Open();
	CHECK_EQUAL(tester.Did(), "");
}

TEST(EditableListKeepsTheNameWithEscOrABlankOne)
{
	EditableListTester tester;
	tester.Open();
	tester.Rename(0, "Uno");
	tester.imgui.Key(ImGuiKey_Escape);
	CHECK_EQUAL(tester.Did(), "");
	CHECK(tester.isOpen);
	tester.Rename(0, "  ");
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Did(), "");
	tester.Rename(0, "One");
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Did(), "");
	CHECK_EQUAL(tester.rows[0].name, "One");
}

TEST(EditableListRemovesWithTheCross)
{
	EditableListTester tester;
	tester.Open();
	CHECK_EQUAL(tester.MarkedRow(), -1);
	tester.imgui.Click(tester.Row(2));
	CHECK_EQUAL(tester.MarkedRow(), 2);
	tester.Did();
	tester.imgui.Click(tester.Cross(0));
	CHECK_EQUAL(tester.Did(), "remove One;");
	// The mark moves up with its row
	CHECK_EQUAL(tester.MarkedRow(), 1);
	tester.imgui.Click(tester.Cross(0));
	CHECK_EQUAL(tester.Did(), "remove Two;");
	// A second click on a cross doesn't rename what has moved there
	tester.imgui.Type("x");
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Did(), "");
	tester.imgui.Click(tester.Cross(0));
	CHECK_EQUAL(tester.Did(), "remove Three;");
}

TEST(EditableListMarksTheRowThatTheAppPicks)
{
	EditableListTester tester;
	tester.list.Mark(1);
	tester.Open();
	CHECK_EQUAL(tester.MarkedRow(), 1);
	tester.list.Mark(std::nullopt);
	tester.imgui.Frame();
	CHECK_EQUAL(tester.MarkedRow(), -1);
}

TEST(EditableListGreysOutTheWholeRow)
{
	EditableListTester tester;
	const ImU32 noteColor = bevel::GetStyle().colors.mutedText;
	tester.rows[0].note = "Note";
	tester.Open();
	CHECK(test::ImGuiTester::Extent(noteColor).GetWidth() > 0);
	tester.rows[0].enabled = false;
	tester.imgui.Frame();
	CHECK(test::ImGuiTester::Extent(noteColor).GetWidth() <= 0);
}

TEST(EditableListKeepsARowThatIsNotEditable)
{
	EditableListTester tester;
	tester.rows[0].editable = false;
	tester.rows[0].tag = "built in";
	tester.Open();
	CHECK(tester.imgui.ReadText().contains("One built in"));
	tester.Rename(0, "Uno");
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Did(), "");
	// There is no cross, so the row gets the click
	tester.imgui.Click(tester.Cross(0));
	CHECK_EQUAL(tester.Did(), "click One;");
	tester.imgui.Click(tester.Cross(2));
	CHECK_EQUAL(tester.Did(), "remove Three;");

	// The tag needs room behind the name
	tester.rows[0].name = std::string(30, 'a');
	CHECK(!tester.imgui.ReadText().contains("built in"));
}

TEST(EditableListRenamesARowThatWasJustAdded)
{
	EditableListTester tester;
	tester.rows.insert(tester.rows.begin() + 1, {.name = "New", .key = "00:01"});
	tester.list.StartRenaming(1);
	tester.Open();
	tester.imgui.Type("Another");
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Did(), "rename New to Another;");
}

// "é" is two bytes, and the name's last one doesn't fit any more
TEST(EditableListCutsALongNameOnlyWhenItIsChanged)
{
	EditableListTester tester;
	tester.rows[0].name = std::string(62, 'a') + "é";
	tester.list.StartRenaming(0);
	tester.Open();
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Did(), "");

	tester.list.StartRenaming(0);
	tester.Open();
	tester.imgui.Key(ImGuiKey_End);
	tester.imgui.Type("b");
	tester.imgui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.rows[0].name, std::string(62, 'a') + "b");
}
