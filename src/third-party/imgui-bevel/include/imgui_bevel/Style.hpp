// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "Palette.hpp"
#include <imgui.h>
#include <span>

namespace bevel
{

// The faces and sizes of the text the controls draw themselves. Toolbar keys (KeyGroup, SegmentedControl) and check
// box captions use the caller's current font instead. Sizes are px at 1x scale; ImGui multiplies them by
// style.FontScaleDpi, which the app sets.
struct Fonts
{
	// nullptr: the font current at the time, at the control's size
	ImFont* regular = nullptr;
	// Popover section headings; nullptr: regular
	ImFont* semiBold = nullptr;
	// The notes of a ComboBox's options; nullptr: regular. Also for the app's own emphasized text, such as a
	// placeholder or a hint, pushed at the size of the text around it.
	ImFont* italic = nullptr;
	// Popover rows
	float bodySize = 13.0f;
	// Values in fields: sliders, combo boxes, push buttons
	float smallSize = 12.0f;
	// Popover section headings and the notes of combo box options
	float captionSize = 11.0f;
	// From one line of a Paragraph or of small print to the next, in font sizes. 1 is too tight for text of several
	// lines, as letters reach out of a line that is as tall as the size.
	float lineHeight = 1.4f;
};

// How strongly list rows are tinted: the selected row and a row being clicked with Palette::accent, a row under the
// mouse with Palette::listHoverTint
inline constexpr float kListSelectedAlpha = 0.14f;
inline constexpr float kListActiveAlpha = 0.22f;
inline constexpr float kListHoveredAlpha = 10.0f / 255.0f;

// Of a field, a list or a dial that can't be used at the moment
inline constexpr float kGreyedOutAlpha = 0.35f;

struct Style
{
	Palette colors;
	// Whether colors is a light theme's, for colours that a palette doesn't hold but that must suit its background
	bool isLight = false;
	Fonts fonts;
	// The corner radius of a key, in px at 1x scale. Every other radius follows from it (troughs and frames one px
	// rounder, the slider grab one px tighter), so this sets how round all the controls look.
	float cornerRadius = 4.0f;
};

// Adds a font compiled into the binary, such as one from imgui_bevel_embed_fonts(), to ImGui's font atlas at
// fonts.bodySize. The atlas reads the bytes in place, so they must outlive it, as static data does.
// The size of such a font is that of its em square, as in CSS and design tools, so that a size in a design is the same
// size here. ImGui's own AddFont functions count from the ascent to the descent instead, which makes the letters
// smaller: those of JetBrains Mono by a quarter. A line is as tall as the size either way, as with "line-height: 1" in
// CSS.
ImFont* AddEmbeddedFont(std::span<const unsigned char> ttf);

// The style every control reads each frame, so a change shows on the next frame. Global, like ImGui::GetStyle().
[[nodiscard]] Style& GetStyle();

// The desktop content scale (ImGui's style.FontScaleDpi, never 0). The controls multiply their 1x px sizes by it.
[[nodiscard]] float DpiScale();

// Optional: sets ImGui's own colours from palette, so plain ImGui windows, scrollbars, lists and widgets match the
// controls. Call it after switching themes too (ApplyTheme does). isLight picks darker borders and scrollbar grabs,
// as a light theme's highlights are near white.
void ApplyImGuiColors(const Palette& palette, bool isLight = false);

} // namespace bevel
