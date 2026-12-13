// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <cstdint>
#include <imgui.h>
#include <imgui_internal.h>
#include <string>
#include <vector>

namespace bevel
{

// Draws a key's icon centred on centre in color
using IconPainter = void (*)(ImDrawList* draw, ImVec2 centre, ImU32 color);

// One key of a KeyGroup: a text label, or a square key with an icon
struct KeySpec
{
	std::string label;
	IconPainter icon{nullptr};
};

// A row of keys sitting in a sunken trough, such as the segments of a SegmentedControl or a play toggle and a
// settings cog. The caller owns which keys are on and decides what a click means. Sized in the current font.
class KeyGroup
{
public:
	KeyGroup(std::string id, std::vector<KeySpec> keys);

	[[nodiscard]] float Width() const;
	[[nodiscard]] static float Height();

	// Draws the trough and its keys at the cursor and advances it like one widget. Bit i of onMask latches key i on;
	// bit i of disabledMask greys it out, so it can't be hovered or clicked. Returns the clicked key, or -1.
	int Render(uint32_t onMask, uint32_t disabledMask = 0);

	// As of the last Render: the key under the mouse (-1 for none), for a tooltip, and where key index was drawn
	[[nodiscard]] int HoveredKey() const noexcept { return _hoveredKey; }
	[[nodiscard]] ImRect KeyRect(size_t index) const;

private:
	[[nodiscard]] float KeyWidth(const KeySpec& key) const;
	void DrawKeyContent(ImDrawList* draw, const KeySpec& key, const ImRect& rect, ImVec2 offset, ImU32 color) const;

	std::string _id;
	std::vector<KeySpec> _keys;
	std::vector<ImRect> _keyRects;
	int _hoveredKey{-1};
};

} // namespace bevel
