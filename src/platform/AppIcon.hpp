// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace platform
{

// In units of the icon's square, which is kAppIconUnits wide
struct IconPoint
{
	float x = 0;
	float y = 0;
};

// A line through the points, with round joins and ends
struct IconStroke
{
	std::span<const IconPoint> points;
	float width = 0;
	uint32_t color = 0; // 0xRRGGBB
};

constexpr float kAppIconUnits = 32;

// The app's icon, "Peak" on the plate Logos: a white spectrum peak on a blue baseline, flat, without a background.
// The launcher shows data/imsdr.svg, which draws the same strokes. Listed in the order they are drawn.
std::span<const IconStroke> AppIconStrokes();

// size × size pixels, row by row from the top, four bytes each: red, green, blue, and an alpha that the colour isn't
// multiplied with
std::vector<uint8_t> RenderAppIcon(int size);

} // namespace platform
