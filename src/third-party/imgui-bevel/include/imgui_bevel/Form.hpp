// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "KeyGroup.hpp"
#include "PushButton.hpp"
#include <cstdint>

namespace bevel
{

// The layout of a form, as a popover or a docked window holds one: section headings, labelled rows of controls, small
// print, and etched rules between them. Its text is set in the regular face at the body size of GetStyle().fonts, which
// the rows' height is measured for.
class Form
{
public:
	// The label in the left column, then the cursor at the control column with the rest of the width for the control.
	// In px at 1x scale: where that column starts, and the height of a control that isn't as tall as a field. With an
	// empty label, the control has the whole width.
	static void Row(const char* label, float controlColumn, float controlHeight = 0.0f);
	// A row with keys, which are a little smaller than in a toolbar. The masks and the result are those of
	// KeyGroup::Render.
	static int KeyRow(
		const char* label, KeyGroup& keys, uint32_t onMask, float controlColumn, uint32_t disabledMask = 0);
	// A row with text in place of a control
	static void TextRow(const char* label, const char* text, float controlColumn);

	// Behind the last control of a row: a small round mark that explains the row in a tooltip
	static void Info(const char* text);
	// Behind the last control of a row: its unit in small print, such as fps after keys
	static void Unit(const char* text);

	// A note in italics at the left and a button at the right end, such as Reset. Returns true when it is clicked.
	static bool ButtonRow(const char* note, PushButton& button, bool isDisabled = false);

	// Small print at the left, in lines as long as there is room, and a button at the right end, such as in a dialog.
	// Returns true when it is clicked.
	static bool CaptionRow(const char* text, PushButton& button);

	static void Section(const char* title);
	// A section heading with keys at its right end, such as the cog of what the form belongs to. It takes the width of
	// SetNextItemWidth, and otherwise the rest of the line. The masks and the result are those of KeyGroup::Render.
	static int Section(
		const char* title, KeyGroup& keys, uint32_t onMask = 0, uint32_t warningMask = 0, uint32_t disabledMask = 0);
	// Small print that says more about the rows above it. Breaks into lines where needed.
	static void Caption(const char* text);
	// The same behind a padlock: why some of the rows above it can't be changed at the moment
	static void LockNote(const char* text);
	// The margin above and below it, in px at 1x scale, comes on top of the form's usual spacing
	static void Rule(float margin = 0.0f);

	// The font, the colour and the spacing. Popover and DockWindow do this for their content.
	static void PushStyle();
	static void PopStyle();
};

} // namespace bevel
