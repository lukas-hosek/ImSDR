// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "Form.hpp"
#include <imgui.h>
#include <imgui_internal.h>
#include <string>

namespace bevel
{

// The edge of its area that a popover sits on. It opens away from it: one at the top edge hangs down.
enum class PopoverEdge
{
	Left,
	Right,
	Top,
	Bottom,
};

// Which way a popover extends from its notch: Left, Centre or Right along a top or bottom edge, Top, Centre or Bottom
// along a left or right one
enum class PopoverHint
{
	Left,
	Right,
	Top,
	Bottom,
	Centre,
};

// The margins around a popover's content: those of a form and of lists, or those of a DockWindow, which draws its
// header up to the frame
enum class PopoverMargins
{
	Form,
	DockWindow,
};

// A row of a list in a popover. Draw its content into rect, which is as wide as the rest of the popover's content.
struct PopoverRow
{
	ImRect rect;
	bool isClicked;
};

// A raised popup panel with a notch that points at the key that opened it. It stays inside an area that the caller
// gives it, which should not contain the key, and scrolls if its content is taller than that. It closes on Esc or a
// click outside, like an ImGui popup. Holds a Form, and lists. It can also be a tooltip or a dialog, with the same
// look.
class Popover
{
public:
	// id must be unique within the window; width in px at 1x scale
	Popover(std::string id, float width, PopoverMargins margins = PopoverMargins::Form)
		: _id(std::move(id)), _width(width), _margins(margins)
	{
	}

	// From the next Begin on
	void SetWidth(float width) { _width = width; }

	// Call in the window that calls Begin
	void Open();

	// Call every frame, with everything in screen px. The popover sits flush on the given edge of the area, extends in
	// the hinted direction and slides along the edge to stay inside. The notch is level with the anchor, as near as the
	// corners allow. When it returns true the popover is open, with the form's style pushed: fill it, then call End.
	bool Begin(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint);
	// The same, but it hangs under the key, with its right edge on the current window's right content edge
	bool Begin(const ImRect& key);
	// As the first Begin, but a tooltip: it shows in each frame that calls this, without Open, and takes neither clicks
	// nor the focus. The caller decides when, such as while an item is hovered.
	bool BeginTooltip(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint);
	// As the first Begin, but a dialog in the middle of the area. Everything behind it is dimmed and can't be used, and
	// only ImGui::CloseCurrentPopup() closes it.
	bool BeginDialog(const ImRect& area);
	void End();

	// As of the last Begin
	[[nodiscard]] bool IsOpen() const noexcept { return _open; }

	// The parts of its form, see Form. The controls of most popovers start at the same column.
	static void Section(const char* title) { Form::Section(title); }
	static void Row(const char* label, float controlColumn = 138.0f, float controlHeight = 0.0f)
	{
		Form::Row(label, controlColumn, controlHeight);
	}
	static void Rule(float margin = 0.0f) { Form::Rule(margin); }
	// One row of a list, from edge to edge of the popover, with the next one right below it. height in screen px.
	// ImGui::IsItemHovered() works for it.
	static PopoverRow ListRow(const char* id, float height, bool selected, bool enabled = true);

private:
	enum class Kind
	{
		Popup,
		Tooltip,
		Dialog,
	};

	bool BeginOnEdge(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint);
	// size.y is 0 to fit the content
	bool BeginWindow(ImVec2 position, ImVec2 pivot, ImVec2 size, ImGuiWindowFlags flags);
	[[nodiscard]] bool BeginImGuiWindow(ImGuiWindowFlags flags) const;
	[[nodiscard]] bool BeginTooltipWindow(ImGuiWindowFlags flags) const;
	[[nodiscard]] ImVec2 Padding() const;

	std::string _id;
	float _width;
	PopoverMargins _margins;
	// What the content needs, in screen px. Unknown until it is drawn, which ImGui does once before it shows a popup.
	float _height{0.0f};
	bool _open{false};
	Kind _kind{Kind::Popup}; // as of the last Begin
};

} // namespace bevel
