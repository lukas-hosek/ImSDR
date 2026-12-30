// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

// The icons of the modules' keys in the folded sidebar, each a bevel::IconPainter
namespace modules::icons
{

// A source, which receives the signal
void DrawAntenna(ImDrawList* draw, const ImRect& key, ImU32 color);
// A radio. It leaves room in the bottom right corner for the radio's number.
void DrawWave(ImDrawList* draw, const ImRect& key, ImU32 color);
// A decoder for the signals of satellites
void DrawSatellite(ImDrawList* draw, const ImRect& key, ImU32 color);
// For the baseband recorder
void DrawTape(ImDrawList* draw, const ImRect& key, ImU32 color);

} // namespace modules::icons
