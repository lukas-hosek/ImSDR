// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>

namespace bevel::detail
{

// The size of a padlock. The design draws it in a square of 16 units.
struct PadlockScale
{
	float unit;
	float lineWidth;
};

// Open, its shackle is raised and ends in the air on the right
void DrawPadlock(ImDrawList* draw, ImVec2 centre, const PadlockScale& scale, bool isOpen, ImU32 color);

} // namespace bevel::detail
