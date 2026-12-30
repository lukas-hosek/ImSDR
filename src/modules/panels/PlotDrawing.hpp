// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui.h>
#include <span>

// What the spectrum and the graphs of the panels have in common, so that they look the same
namespace modules
{

// Between two colours: 0 is from, 1 is to
ImU32 MixedColor(ImU32 from, ImU32 to, float amount);

// Of the lines behind a trace, in a well
ImU32 PlotGridColor();
ImU32 PlotTraceColor();

// A trace, and the area under it down to bottom
void DrawTrace(ImDrawList* draw, std::span<const ImVec2> points, float bottom);

// One pixel wide, at 1x scale, from the start along the given length to the right or down
void DrawDashedLine(ImDrawList* draw, ImVec2 start, float length, bool isVertical, ImU32 color);

} // namespace modules
