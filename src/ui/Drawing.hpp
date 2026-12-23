// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui.h>
#include <imgui_internal.h>
#include <string>
#include <string_view>

namespace ui
{

// Of the top bar's keys and dials, and the keys of the folded sidebar
constexpr float kToolbarFontSize = 15.0f;
// Of a dialog, and between its heading, its rules and what is between them, at 1x scale
constexpr float kDialogWidth = 432.0f;
constexpr float kDialogPartGap = 12.0f;

// A size in px at 1x scale, for the current scale, in whole pixels
[[nodiscard]] float Scaled(float size);

// Text in the current font and the middle of a row of a list, from left on
void DrawCell(const ImRect& row, float left, ImU32 color, std::string_view text);
[[nodiscard]] float TextWidth(std::string_view text);

// For a part of a window whose items are placed by hand. Text as an item, unlike in DrawCell(), so that the window's
// size takes it in.
void TextAt(ImVec2 position, ImU32 color, const std::string& text);
void TextLeftOf(float right, float top, ImU32 color, const std::string& text);
// Tells the window how far the part reaches, and where the next one starts
void EndPlacedItems(ImVec2 origin, ImVec2 size);

// One pixel wide, at 1x scale, from the start along the given length to the right or down
void DrawDashedLine(ImDrawList* draw, ImVec2 start, float length, bool isVertical, ImU32 color);

} // namespace ui
