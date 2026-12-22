// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/WaterfallPalette.hpp"

#include <algorithm>
#include <cmath>
#include <imgui.h>

namespace ui
{

constexpr WaterfallPalette kPalettes[] = {
	{"Classic", {IM_COL32(0, 0, 12, 255), IM_COL32(0, 22, 110, 255), IM_COL32(0, 150, 220, 255),
		IM_COL32(240, 230, 30, 255), IM_COL32(240, 60, 15, 255), IM_COL32(255, 255, 255, 255)}},
	{"Navy", {IM_COL32(12, 15, 21, 255), IM_COL32(20, 34, 63, 255), IM_COL32(30, 79, 168, 255),
		IM_COL32(59, 130, 246, 255), IM_COL32(147, 197, 253, 255), IM_COL32(255, 255, 255, 255)}},
	{"Crimson", {IM_COL32(16, 15, 15, 255), IM_COL32(37, 16, 16, 255), IM_COL32(103, 21, 21, 255),
		IM_COL32(239, 68, 68, 255), IM_COL32(252, 165, 165, 255), IM_COL32(255, 255, 255, 255)}},
	{"hax0r", {IM_COL32(12, 16, 13, 255), IM_COL32(12, 40, 20, 255), IM_COL32(5, 93, 38, 255),
		IM_COL32(23, 205, 79, 255), IM_COL32(172, 255, 189, 255), IM_COL32(255, 255, 255, 255)}},
	{"Turbo", {IM_COL32(48, 18, 59, 255), IM_COL32(40, 110, 230, 255), IM_COL32(26, 228, 182, 255),
		IM_COL32(164, 252, 60, 255), IM_COL32(251, 128, 34, 255), IM_COL32(122, 4, 3, 255)}},
	{"Gray", {IM_COL32(8, 8, 10, 255), IM_COL32(40, 42, 48, 255), IM_COL32(90, 94, 104, 255),
		IM_COL32(150, 155, 165, 255), IM_COL32(210, 214, 222, 255), IM_COL32(255, 255, 255, 255)}},
};

std::span<const WaterfallPalette> WaterfallPalettes() { return kPalettes; }

std::array<uint32_t, 256> WaterfallPalette::Colors() const
{
	std::array<uint32_t, 256> colors;
	for (size_t index = 0; index < colors.size(); ++index)
	{
		const float position = static_cast<float>(index * (stops.size() - 1)) / static_cast<float>(colors.size() - 1);
		const size_t stop = std::min(static_cast<size_t>(position), stops.size() - 2);
		const float fraction = position - static_cast<float>(stop);
		uint32_t color = 0;
		for (int shift = 0; shift < 32; shift += 8)
		{
			const float from = static_cast<float>(stops[stop] >> shift & 0xff);
			const float to = static_cast<float>(stops[stop + 1] >> shift & 0xff);
			color |= static_cast<uint32_t>(std::lround(from + (to - from) * fraction)) << shift;
		}
		colors[index] = color;
	}
	return colors;
}

} // namespace ui
