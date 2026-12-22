// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "Palette.hpp"

// The shipped colour palettes. The library registers each as a theme (ThemeRegistry.hpp), which is how an app lists
// and switches them. Navy, Crimson and Hax0r are dark; Frost, Bone and Daylight are light.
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
	.grabHighlight = IM_COL32(252, 165, 165, 255),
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
	.popoverInnerShadow = IM_COL32(14, 13, 13, 255),
};

// Near-black surfaces with a barely visible green tint, and a bright green accent. Each neutral has the luma of its
// Navy counterpart. The warnings are orange, as Navy's amber is too close to the green.
inline constexpr Palette Hax0r{
	.text = IM_COL32(230, 237, 232, 255),
	.valueText = IM_COL32(201, 211, 203, 255),
	.mutedText = IM_COL32(157, 172, 161, 255),

	.accent = IM_COL32(23, 205, 79, 255),
	.accentText = IM_COL32(76, 247, 113, 255),
	.accentTextHover = IM_COL32(172, 255, 189, 255),
	.grabHighlight = IM_COL32(172, 255, 189, 255),
	.grabShadow = IM_COL32(0, 110, 41, 255),

	.background = IM_COL32(11, 15, 12, 255),
	.outline = IM_COL32(5, 7, 5, 255),
	.etchHighlight = IM_COL32(40, 47, 42, 255),

	.keyFace = IM_COL32(40, 47, 42, 255),
	.keyFaceHover = IM_COL32(48, 57, 51, 255),
	.keyFaceHeld = IM_COL32(27, 32, 28, 255),
	.keyFaceOn = IM_COL32(21, 26, 22, 255),
	.keyFaceOnHover = IM_COL32(26, 31, 27, 255),
	.keyHighlight = IM_COL32(74, 83, 76, 255),
	.keyHighlightHover = IM_COL32(87, 97, 90, 255),
	.keyShadow = IM_COL32(19, 23, 20, 255),
	.keyOnHighlight = IM_COL32(46, 55, 49, 255),

	.wellFill = IM_COL32(12, 16, 13, 255),
	.wellShadow = IM_COL32(0, 0, 0, 255),
	.wellHighlight = IM_COL32(43, 52, 46, 255),
	.sliderTick = IM_COL32(77, 86, 79, 255),

	.popoverBg = IM_COL32(24, 29, 25, 255),
	.popoverHighlight = IM_COL32(61, 70, 63, 255),
	.popoverInnerShadow = IM_COL32(11, 15, 12, 255),

	.warn = IM_COL32(254, 120, 2, 255),
};

// Navy's light twin: cool grey surfaces with the blue accent. The surface stays off white so the lit edge has room;
// in a light theme the dark edges carry the depth, and the accent texts go darker than the accent.
inline constexpr Palette Frost{
	.text = IM_COL32(24, 32, 42, 255),
	.valueText = IM_COL32(48, 57, 68, 255),
	.mutedText = IM_COL32(74, 83, 95, 255),

	.accent = IM_COL32(54, 114, 233, 255),
	.accentText = IM_COL32(6, 67, 181, 255),
	.accentTextHover = IM_COL32(0, 47, 161, 255),
	.grabHighlight = IM_COL32(101, 166, 255, 255),
	.grabShadow = IM_COL32(6, 67, 181, 255),

	.background = IM_COL32(214, 221, 230, 255),
	.outline = IM_COL32(100, 105, 113, 255),
	.etchHighlight = IM_COL32(244, 251, 255, 255),

	.keyFace = IM_COL32(226, 233, 241, 255),
	.keyFaceHover = IM_COL32(234, 241, 250, 255),
	.keyFaceHeld = IM_COL32(205, 211, 220, 255),
	.keyFaceOn = IM_COL32(198, 205, 213, 255),
	.keyFaceOnHover = IM_COL32(205, 211, 220, 255),
	.keyHighlight = IM_COL32(255, 255, 255, 255),
	.keyHighlightHover = IM_COL32(255, 255, 255, 255),
	.keyShadow = IM_COL32(150, 156, 164, 255),
	.keyOnHighlight = IM_COL32(229, 236, 245, 255),
	.onInnerShadow = IM_COL32(0, 0, 0, 38),

	.wellFill = IM_COL32(200, 206, 215, 255),
	.wellShadow = IM_COL32(123, 129, 137, 255),
	.wellHighlight = IM_COL32(247, 254, 255, 255),
	.sliderTick = IM_COL32(123, 129, 137, 255),

	.popoverBg = IM_COL32(231, 237, 246, 255),
	.popoverHighlight = IM_COL32(255, 255, 255, 255),
	.popoverInnerShadow = IM_COL32(178, 184, 192, 255),
	.popoverShadow = IM_COL32(0, 0, 0, 46),
	.listHoverTint = IM_COL32(0, 0, 0, 255),

	.warn = IM_COL32(122, 70, 0, 255),
};

// Warm off-white surfaces with the red accent, each neutral at the luma of its Frost counterpart
inline constexpr Palette Bone{
	.text = IM_COL32(36, 30, 25, 255),
	.valueText = IM_COL32(61, 55, 49, 255),
	.mutedText = IM_COL32(88, 81, 76, 255),

	.accent = IM_COL32(215, 52, 49, 255),
	.accentText = IM_COL32(162, 0, 0, 255),
	.accentTextHover = IM_COL32(140, 0, 0, 255),
	.grabHighlight = IM_COL32(255, 109, 98, 255),
	.grabShadow = IM_COL32(162, 0, 0, 255),

	.background = IM_COL32(224, 219, 215, 255),
	.outline = IM_COL32(109, 104, 100, 255),
	.etchHighlight = IM_COL32(254, 249, 245, 255),

	.keyFace = IM_COL32(236, 231, 227, 255),
	.keyFaceHover = IM_COL32(244, 239, 235, 255),
	.keyFaceHeld = IM_COL32(215, 209, 205, 255),
	.keyFaceOn = IM_COL32(208, 203, 199, 255),
	.keyFaceOnHover = IM_COL32(215, 209, 205, 255),
	.keyHighlight = IM_COL32(255, 255, 255, 255),
	.keyHighlightHover = IM_COL32(255, 255, 255, 255),
	.keyShadow = IM_COL32(159, 154, 150, 255),
	.keyOnHighlight = IM_COL32(239, 234, 230, 255),
	.onInnerShadow = IM_COL32(0, 0, 0, 38),

	.wellFill = IM_COL32(210, 205, 201, 255),
	.wellShadow = IM_COL32(132, 127, 123, 255),
	.wellHighlight = IM_COL32(255, 252, 248, 255),
	.sliderTick = IM_COL32(132, 127, 123, 255),

	.popoverBg = IM_COL32(241, 236, 232, 255),
	.popoverHighlight = IM_COL32(255, 255, 255, 255),
	.popoverInnerShadow = IM_COL32(187, 182, 178, 255),
	.popoverShadow = IM_COL32(0, 0, 0, 46),
	.listHoverTint = IM_COL32(0, 0, 0, 255),

	.warn = IM_COL32(122, 70, 0, 255),
};

// Near-white surfaces for bright rooms and screen captures, with a deep blue accent
inline constexpr Palette Daylight{
	.text = IM_COL32(9, 14, 17, 255),
	.valueText = IM_COL32(34, 39, 42, 255),
	.mutedText = IM_COL32(80, 86, 90, 255),

	.accent = IM_COL32(0, 121, 191, 255),
	.accentText = IM_COL32(0, 88, 155, 255),
	.accentTextHover = IM_COL32(0, 70, 136, 255),
	.grabHighlight = IM_COL32(48, 175, 248, 255),
	.grabShadow = IM_COL32(0, 82, 149, 255),

	.background = IM_COL32(241, 246, 248, 255),
	.outline = IM_COL32(113, 117, 119, 255),
	.etchHighlight = IM_COL32(255, 255, 255, 255),

	.keyFace = IM_COL32(250, 254, 255, 255),
	.keyFaceHover = IM_COL32(255, 255, 255, 255),
	.keyFaceHeld = IM_COL32(225, 229, 232, 255),
	.keyFaceOn = IM_COL32(218, 223, 225, 255),
	.keyFaceOnHover = IM_COL32(223, 228, 230, 255),
	.keyHighlight = IM_COL32(255, 255, 255, 255),
	.keyHighlightHover = IM_COL32(255, 255, 255, 255),
	.keyShadow = IM_COL32(161, 165, 168, 255),
	.keyOnHighlight = IM_COL32(248, 253, 255, 255),
	.onInnerShadow = IM_COL32(0, 0, 0, 38),

	.wellFill = IM_COL32(226, 231, 233, 255),
	.wellShadow = IM_COL32(143, 147, 149, 255),
	.wellHighlight = IM_COL32(255, 255, 255, 255),
	.sliderTick = IM_COL32(137, 141, 143, 255),

	.popoverBg = IM_COL32(255, 255, 255, 255),
	.popoverHighlight = IM_COL32(255, 255, 255, 255),
	.popoverInnerShadow = IM_COL32(205, 210, 212, 255),
	.popoverShadow = IM_COL32(0, 0, 0, 46),
	.listHoverTint = IM_COL32(0, 0, 0, 255),

	.warn = IM_COL32(138, 82, 0, 255),
};

} // namespace bevel::themes
