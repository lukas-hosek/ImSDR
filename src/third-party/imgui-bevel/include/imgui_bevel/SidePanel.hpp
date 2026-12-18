// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "KeyGroup.hpp"
#include <cstdint>
#include <imgui.h>
#include <imgui_internal.h>
#include <string>

namespace bevel
{

// A column of docked windows along an edge of the main window, under a heading with a key that folds it, such as to a
// Rail. The windows lie a gap apart, and scroll together when they don't fit. Its width belongs to the caller, who can
// let a Splitter change it.
class SidePanel
{
public:
	// id must be unique within the window around it
	explicit SidePanel(std::string id);

	// At the cursor, size in screen px. The user's click on the fold key sets isFolded. When it returns true, add the
	// windows, such as DockWindows. Call End in any case.
	bool Begin(const char* title, ImVec2 size, bool& isFolded);
	void End();

	// A heading over the windows that follow, with keys at its right end, such as one that adds another window. The
	// masks and the result are those of KeyGroup::Render.
	int Section(const char* title, KeyGroup& keys, uint32_t onMask = 0);

	// The windows that follow stand at the bottom of the column while there is room, and otherwise right below the ones
	// before, to scroll with them. At most once between Begin and End.
	void AlignRestToBottom();

private:
	void RenderScrollbar(ImGuiWindow& column, const ImRect& track);

	std::string _id;
	KeyGroup _foldKey;
	// Of the last frame: whether the windows were taller than the column, so that the scrollbar takes its room
	bool _isOverfull{false};
	ImRect _scrollbar;
	// The room left above the windows at the bottom, and where they began, in the column
	float _roomAboveRest{0.0f};
	float _restTop{-1.0f};
	// Of the last frame, as the windows at the bottom are placed before they are drawn
	float _restHeight{0.0f};
	ImGuiWindow* _column{nullptr};
	// Between the top of the thumb and the mouse where the drag began
	float _grabOffset{0.0f};
};

} // namespace bevel
