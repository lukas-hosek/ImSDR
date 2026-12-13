// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>
#include <string>

namespace bevel
{

// A raised popup panel hanging under the key that opened it, with a notch pointing up at that key. Its right edge
// sits on the current window's right content edge, so it covers the far end of the panel rather than its middle.
// It closes on Esc or a click outside, like an ImGui popup. Holds a form: section headings, labelled rows of fields
// and etched rules between them. Its content is set in the regular face at the body size of GetStyle().fonts, which
// the form's row height is measured for.
class Popover
{
public:
	// id must be unique within the window; width in px at 1x scale
	Popover(std::string id, float width) : _id(std::move(id)), _width(width) {}

	// Call in the window that calls Begin
	void Open();

	// Call every frame. anchor is the key that opens the popover, in screen px. When it returns true the popover is
	// open, with the body font pushed: fill it, then call End.
	bool Begin(const ImRect& anchor);
	void End();

	// As of the last Begin
	[[nodiscard]] bool IsOpen() const noexcept { return _open; }

	// Form layout inside the popover
	static void Section(const char* title);
	// The label in the left column, then the cursor at the control column with the rest of the width for the control
	static void Row(const char* label);
	static void Rule();

private:
	static void PushContentStyle(float scale);
	static void PopContentStyle();
	static void DrawNotch(ImDrawList* draw, float centreX, float top);

	std::string _id;
	float _width;
	bool _open{false};
};

} // namespace bevel
