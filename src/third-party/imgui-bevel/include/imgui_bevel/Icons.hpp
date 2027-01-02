// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>

// Icons that most apps need, each an IconPainter for a KeyGroup
namespace bevel::icons
{

// How large to draw an icon in key: 1 in a toolbar key at 1x scale. The icons are drawn for a 15 px font, and an app's
// own painters can use it too.
[[nodiscard]] float IconScale(const ImRect& key);

// For playing something, back to its start, stopping it and taking it out
void DrawPlay(ImDrawList* draw, const ImRect& key, ImU32 color);
void DrawToStart(ImDrawList* draw, const ImRect& key, ImU32 color);
void DrawStop(ImDrawList* draw, const ImRect& key, ImU32 color);
void DrawEject(ImDrawList* draw, const ImRect& key, ImU32 color);
// For settings
void DrawCog(ImDrawList* draw, const ImRect& key, ImU32 color);
// For adding
void DrawPlus(ImDrawList* draw, const ImRect& key, ImU32 color);
// For removing or closing
void DrawCross(ImDrawList* draw, const ImRect& key, ImU32 color);
// Three dots, for a key that opens a dialog with more
void DrawEllipsis(ImDrawList* draw, const ImRect& key, ImU32 color);
// For recording: a dot, and a ring for a recording that waits to begin
void DrawRecord(ImDrawList* draw, const ImRect& key, ImU32 color);
void DrawRecordRing(ImDrawList* draw, const ImRect& key, ImU32 color);
// For a list of bookmarks, and for adding one
void DrawBookmark(ImDrawList* draw, const ImRect& key, ImU32 color);
void DrawBookmarkPlus(ImDrawList* draw, const ImRect& key, ImU32 color);
// For locking something: closed while it is locked, and open while it isn't
void DrawPadlock(ImDrawList* draw, const ImRect& key, ImU32 color);
void DrawPadlockOpen(ImDrawList* draw, const ImRect& key, ImU32 color);
// For folding a panel at the left edge, and for unfolding it
void DrawChevronsLeft(ImDrawList* draw, const ImRect& key, ImU32 color);
void DrawChevronsRight(ImDrawList* draw, const ImRect& key, ImU32 color);

} // namespace bevel::icons
