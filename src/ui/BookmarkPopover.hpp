// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui.h>
#include <imgui_bevel/EditableList.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/Popover.hpp>
#include <imgui_internal.h>
#include <optional>
#include <span>
#include <string>

namespace ui
{

struct BookmarkListLayout
{
	const char* title; // "BOOKMARKS"
	const char* hint; // "Click to jump · double-click to rename"
	float width; // in px at 1x scale, like the columns
	bevel::EditableListColumns columns;
};

// A list of bookmarks: the keys that add one and open the list, and the popover with it. Both lists of ImSDR, that of
// the spectrum and that of the player, look and work like this. The caller has the bookmarks.
class BookmarkPopover final
{
public:
	// Both lists are in the same window, so each needs an id of its own
	BookmarkPopover(const std::string& id, const BookmarkListLayout& layout);

	[[nodiscard]] float KeysWidth() const { return _keys.Width(); } // in the current font
	// At the cursor and in the current font. True if the user wants another bookmark: call EditAdded() with its row.
	[[nodiscard]] bool RenderKeys(bool canAdd);
	// Opens the list, with the name of the new bookmark ready to be changed
	void EditAdded(size_t row);
	// After the keys, in every frame. The popover sits on the edge of the area that is next to the keys.
	[[nodiscard]] std::optional<bevel::EditableListAction> RenderList(
		const ImRect& area, bevel::PopoverEdge edge, std::span<const bevel::EditableRow> rows);
	// As the bookmark that was picked last
	void Mark(size_t row) { _list.Mark(row); }
	// Before the rows become those of another list. Returns what was still typed for the old one.
	[[nodiscard]] std::optional<bevel::EditableListAction> LeaveList();

private:
	enum Key
	{
		kAddKey,
		kListKey,
	};

	const BookmarkListLayout _layout;
	bevel::KeyGroup _keys;
	bevel::Popover _popover;
	bevel::EditableList _list;
};

} // namespace ui
