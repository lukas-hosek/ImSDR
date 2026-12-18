// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui.h>

namespace ui
{

// A size in px at 1x scale, for the current scale, in whole pixels
[[nodiscard]] float Scaled(float size);

// One pixel wide, at 1x scale, from the start along the given length to the right or down
void DrawDashedLine(ImDrawList* draw, ImVec2 start, float length, bool isVertical, ImU32 color);

} // namespace ui
