// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>

// Icons that most apps need, each an IconPainter for a KeyGroup
namespace bevel::icons
{

void DrawPlay(ImDrawList* draw, const ImRect& key, ImU32 color);
// For settings
void DrawCog(ImDrawList* draw, const ImRect& key, ImU32 color);

} // namespace bevel::icons
