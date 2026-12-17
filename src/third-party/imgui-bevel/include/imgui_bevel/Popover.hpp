// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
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

// A row of a list in a popover. Draw its content into rect, which is as wide as the rest of the popover's content.
struct PopoverRow
{
	ImRect rect;
	bool isClicked;
};

// A raised popup panel with a notch that points at the key that opened it. It stays inside an area that the caller
// gives it, which should not contain the key, and scrolls if its content is taller than that. It closes on Esc or a
// click outside, like an ImGui popup. Holds a form: section headings, labelled rows of fields, lists, and etched rules
// between them. Its content is set in the regular face at the body size of GetStyle().fonts, which the form's row
// height is measured for.
class Popover
{
public:
	// id must be unique within the window; width in px at 1x scale
	Popover(std::string id, float width) : _id(std::move(id)), _width(width) {}

	// Call in the window that calls Begin
	void Open();

	// Call every frame, with everything in screen px. The popover sits flush on the given edge of the area, extends in
	// the hinted direction and slides along the edge to stay inside. The notch is level with the anchor, as near as the
	// corners allow. When it returns true the popover is open, with the body font pushed: fill it, then call End.
	bool Begin(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint);
	// The same, but it hangs under the key, with its right edge on the current window's right content edge
	bool Begin(const ImRect& key);
	void End();

	// As of the last Begin
	[[nodiscard]] bool IsOpen() const noexcept { return _open; }

	// Form layout inside the popover
	static void Section(const char* title);
	// The label in the left column, then the cursor at the control column with the rest of the width for the control.
	// In px at 1x scale: where that column starts, and the height of a control that isn't as tall as a field.
	static void Row(const char* label, float controlColumn = 138.0f, float controlHeight = 0.0f);
	static void Rule();
	// One row of a list, from edge to edge of the popover, with the next one right below it. height in screen px.
	// ImGui::IsItemHovered() works for it.
	static PopoverRow ListRow(const char* id, float height, bool selected, bool enabled = true);

private:
	// size.y is 0 to fit the content
	bool BeginWindow(ImVec2 position, ImVec2 pivot, ImVec2 size, ImGuiWindowFlags flags);
	static void PushContentStyle(float scale);
	static void PopContentStyle();

	std::string _id;
	float _width;
	// What the content needs, in screen px. Unknown until it is drawn, which ImGui does once before it shows a popup.
	float _height{0.0f};
	bool _open{false};
};

} // namespace bevel
