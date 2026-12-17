// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>

namespace bevel
{

// The colours of the bevelled controls. They are lit from the top left: a raised key has a lit top/left edge and a
// dark bottom/right one, and a well sunk into the surface has them the other way round.
//
// Every field defaults to the Navy theme, so Palette{} is Navy and a custom theme names only what it changes:
//     constexpr bevel::Palette Teal{.accent = ..., .accentText = ..., .accentTextHover = ..., .grabShadow = ...};
// Designated initializers must follow the declaration order, so each group below stays together.
struct Palette
{
	// Text: values in fields and hovered labels; form row labels and idle captions; idle key labels and section
	// headings
	ImU32 text = IM_COL32(230, 234, 242, 255);
	ImU32 valueText = IM_COL32(200, 208, 222, 255);
	ImU32 mutedText = IM_COL32(155, 168, 185, 255);

	// Accent: the slider grab's face; labels of keys latched on and check marks; the same hovered; the grab's lit edge
	// (always lighter than the accent, while the hovered label goes darker in a light theme); the grab's dark edge
	ImU32 accent = IM_COL32(59, 130, 246, 255);
	ImU32 accentText = IM_COL32(96, 165, 250, 255);
	ImU32 accentTextHover = IM_COL32(147, 197, 253, 255);
	ImU32 grabHighlight = IM_COL32(147, 197, 253, 255);
	ImU32 grabShadow = IM_COL32(30, 79, 168, 255);

	// Surface: what the controls sit on; the darkest line, around standalone keys, the popover and etched frames; the
	// light line of an etched frame
	ImU32 background = IM_COL32(11, 13, 18, 255);
	ImU32 outline = IM_COL32(5, 6, 10, 255);
	ImU32 etchHighlight = IM_COL32(38, 44, 58, 255);

	// Keys, raised: the face idle, hovered, held, latched on, and latched on and hovered; the lit top/left edge, idle
	// and hovered; the dark bottom/right edge; the lit bottom/right edge of a key sunk by being latched on; the
	// translucent second line inside a latched key's dark top/left edge, so it reads deeper than held
	ImU32 keyFace = IM_COL32(39, 44, 60, 255);
	ImU32 keyFaceHover = IM_COL32(47, 53, 73, 255);
	ImU32 keyFaceHeld = IM_COL32(26, 30, 41, 255);
	ImU32 keyFaceOn = IM_COL32(20, 24, 34, 255);
	ImU32 keyFaceOnHover = IM_COL32(24, 29, 40, 255);
	ImU32 keyHighlight = IM_COL32(70, 79, 106, 255);
	ImU32 keyHighlightHover = IM_COL32(83, 93, 123, 255);
	ImU32 keyShadow = IM_COL32(18, 21, 29, 255);
	ImU32 keyOnHighlight = IM_COL32(44, 51, 70, 255);
	ImU32 onInnerShadow = IM_COL32(0, 0, 0, 89);

	// Wells, sunk (troughs, slider and combo fields, check boxes): the fill; the dark top/left edge; the lit
	// bottom/right edge, which is also the light half of a rule; the stop marks along a slider
	ImU32 wellFill = IM_COL32(12, 15, 21, 255);
	ImU32 wellShadow = IM_COL32(0, 0, 0, 255);
	ImU32 wellHighlight = IM_COL32(42, 48, 66, 255);
	ImU32 sliderTick = IM_COL32(75, 82, 102, 255);

	// Popover, raised (also the combo box's and theme picker's lists): the panel's fill; its inner lit edge; its
	// inner dark edge; the translucent drop shadow under it; the tint behind a list row under the mouse, white on a
	// dark theme and black on a light one, used at kListHoveredAlpha
	ImU32 popoverBg = IM_COL32(23, 27, 38, 255);
	ImU32 popoverHighlight = IM_COL32(58, 66, 88, 255);
	ImU32 popoverInnerShadow = IM_COL32(11, 13, 18, 255);
	ImU32 popoverShadow = IM_COL32(0, 0, 0, 153);
	ImU32 listHoverTint = IM_COL32(255, 255, 255, 255);

	// Trouble, such as a level that is too high: for warnings only, so that it stands out
	ImU32 warn = IM_COL32(245, 165, 36, 255);
};

// The color with its alpha multiplied by alphaScale (0..1)
[[nodiscard]] ImU32 WithAlpha(ImU32 color, float alphaScale);

} // namespace bevel
