// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "Popover.hpp"
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace bevel
{

// One row of an EditableList
struct EditableRow
{
	// The user can change it in place. It gets the room that the other columns leave.
	std::string name;
	// Right behind the name, such as "yours" in a list where not all are
	std::string tag{};
	// Before the name, such as a time
	std::string key{};
	// After the name, ending at the same x in every row, such as a number
	std::string value{};
	// Small and muted, the last one
	std::string note{};
	// A greyed-out row can be renamed and removed, but not clicked
	bool enabled = true;
	// One that isn't can only be clicked, such as those that come with the app
	bool editable = true;
	// While the mouse is over the row, such as why it is greyed out
	std::string tooltip{};
};

// How wide the other columns are, in px at 1x scale, without the gaps between them. One of no width isn't drawn.
struct EditableListColumns
{
	float key = 0.0f;
	float value = 0.0f;
	float note = 0.0f;
};

// What the user did with one of the rows. The caller owns them and makes the change.
struct EditableListAction
{
	enum class Kind
	{
		Click,
		Rename,
		Remove,
	};

	Kind kind;
	size_t row;
	std::string name{}; // the new one, for Rename
};

// A list in a popover, of things that the user named: a click picks a row, a double click renames it in place, and the
// small cross at its right end removes it. Enter or a click elsewhere takes the new name, Esc or an empty one keeps the
// old. The row picked last stays marked.
class EditableList
{
public:
	// id must be unique within the window
	EditableList(std::string id, EditableListColumns columns) : _id(std::move(id)), _columns(columns) {}

	// Inside a Popover
	std::optional<EditableListAction> Render(std::span<const EditableRow> rows);

	// As the row picked last, if that happened elsewhere, or none when the rows become those of another list
	void Mark(std::optional<size_t> row) { _marked = row; }
	// Marks the row and renames it as soon as it is drawn, such as one that was just added
	void StartRenaming(size_t row);
	// For every frame in which the list isn't drawn: what is typed when its popover closes counts
	std::optional<EditableListAction> FinishRenaming();

private:
	struct Renaming
	{
		size_t row;
		bool hasField = false; // ImGui has the text, and the focus is in the field
	};

	std::optional<EditableListAction> RenderRow(size_t index, const EditableRow& row);
	// Returns true when the user is done
	bool RenderNameField(const ImRect& rect, const std::string& name);

	std::string _id;
	EditableListColumns _columns;
	std::optional<size_t> _marked; // the row picked last
	std::optional<Renaming> _renaming;
	std::string _oldName; // as the field showed it at first
	std::array<char, 64> _typedName{};
};

} // namespace bevel
