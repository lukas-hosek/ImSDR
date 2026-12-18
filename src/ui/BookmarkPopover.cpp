// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/BookmarkPopover.hpp"

#include <format>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace ui
{

BookmarkPopover::BookmarkPopover(const std::string& id, const BookmarkListLayout& layout)
	: _layout(layout), _keys(id, {{"add", bevel::icons::DrawBookmarkPlus}, {"list", bevel::icons::DrawBookmark}}),
	  _popover(id + " popover", layout.width), _list(id + " list", layout.columns)
{
}

bool BookmarkPopover::RenderKeys(bool canAdd)
{
	const uint32_t onMask = _popover.IsOpen() ? 1u << kListKey : 0u;
	const int clicked = _keys.Render(onMask, canAdd ? 0u : 1u << kAddKey);
	if (clicked == kListKey)
		_popover.Open();
	if (const int hovered = _keys.HoveredKey(); hovered >= 0)
		bevel::Tooltip(hovered == kAddKey ? "Add bookmark" : "Bookmarks");
	return clicked == kAddKey;
}

void BookmarkPopover::EditAdded(size_t row)
{
	_popover.Open();
	_list.StartRenaming(row);
}

std::optional<bevel::EditableListAction> BookmarkPopover::LeaveList()
{
	_list.Mark(std::nullopt);
	return _list.FinishRenaming();
}

std::optional<bevel::EditableListAction> BookmarkPopover::RenderList(
	const ImRect& area, bevel::PopoverEdge edge, std::span<const bevel::EditableRow> rows)
{
	const ImVec2 anchor = _keys.KeyRect(kListKey).GetCenter();
	if (!_popover.Begin(area, edge, anchor, bevel::PopoverHint::Left))
		return _list.FinishRenaming();
	bevel::Form::Section(std::format("{} · {}", _layout.title, rows.size()).c_str());
	if (rows.empty())
		bevel::Form::Caption("No bookmarks yet");
	std::optional<bevel::EditableListAction> action = _list.Render(rows);
	bevel::Form::Rule();
	bevel::Form::Caption(_layout.hint);
	_popover.End();
	return action;
}

} // namespace ui
