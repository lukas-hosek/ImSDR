// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "Palette.hpp"

// The shipped colour themes. Switch with `bevel::GetStyle().colors = bevel::themes::Crimson;`, at any time.
namespace bevel::themes
{

// Dark navy surfaces with a blue accent: the original look, and the default
inline constexpr Palette Navy{};

// Charcoal surfaces with a hint of warmth and a red accent. Each neutral has the luma of its Navy counterpart and the
// accents follow Navy's lightness steps, so the bevels read just as deep.
inline constexpr Palette Crimson{
	.text = IM_COL32(235, 233, 232, 255),
	.valueText = IM_COL32(209, 207, 206, 255),
	.mutedText = IM_COL32(168, 165, 164, 255),

	.accent = IM_COL32(239, 68, 68, 255),
	.accentText = IM_COL32(248, 113, 113, 255),
	.accentTextHover = IM_COL32(252, 165, 165, 255),
	.grabShadow = IM_COL32(185, 28, 28, 255),

	.background = IM_COL32(14, 13, 13, 255),
	.outline = IM_COL32(7, 6, 6, 255),
	.etchHighlight = IM_COL32(45, 44, 44, 255),

	.keyFace = IM_COL32(46, 44, 44, 255),
	.keyFaceHover = IM_COL32(56, 54, 54, 255),
	.keyFaceHeld = IM_COL32(31, 30, 30, 255),
	.keyFaceOn = IM_COL32(25, 24, 24, 255),
	.keyFaceOnHover = IM_COL32(30, 29, 29, 255),
	.keyHighlight = IM_COL32(81, 79, 79, 255),
	.keyHighlightHover = IM_COL32(95, 93, 93, 255),
	.keyShadow = IM_COL32(22, 21, 21, 255),
	.keyOnHighlight = IM_COL32(52, 51, 51, 255),

	.wellFill = IM_COL32(16, 15, 15, 255),
	.wellShadow = IM_COL32(0, 0, 0, 255),
	.wellHighlight = IM_COL32(50, 48, 48, 255),
	.sliderTick = IM_COL32(84, 82, 82, 255),

	.popoverBg = IM_COL32(28, 27, 27, 255),
	.popoverHighlight = IM_COL32(68, 66, 66, 255),
};

} // namespace bevel::themes
