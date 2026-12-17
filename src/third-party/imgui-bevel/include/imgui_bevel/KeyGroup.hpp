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

// Draws a key's icon in color, centred in key (already moved with a sunk key's label). The rect lets an icon size
// itself to the key.
using IconPainter = void (*)(ImDrawList* draw, const ImRect& key, ImU32 color);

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
	// The trough's height for the current font: the font size plus room above and below
	[[nodiscard]] static float Height();

	// Sets the trough's height in screen px, such as a line's height to fit a key into a status line; 0 (the default)
	// takes Height(). Keys get narrower with it: an icon key stays square.
	void SetHeight(float height) noexcept { _height = height; }

	// Draws the trough and its keys at the cursor and advances it like one widget. Bit i of onMask latches key i on;
	// bit i of disabledMask greys it out, so it can't be hovered or clicked; a greyed-out key that is on still looks
	// pressed. Returns the clicked key, or -1.
	int Render(uint32_t onMask, uint32_t disabledMask = 0);

	// As of the last Render: the key under the mouse (-1 for none), for a tooltip, and where key index was drawn
	[[nodiscard]] int HoveredKey() const noexcept { return _hoveredKey; }
	[[nodiscard]] ImRect KeyRect(size_t index) const;

private:
	[[nodiscard]] float TroughHeight() const;
	[[nodiscard]] float KeyWidth(const KeySpec& key) const;
	void DrawKeyContent(ImDrawList* draw, const KeySpec& key, const ImRect& rect, ImVec2 offset, ImU32 color) const;

	std::string _id;
	std::vector<KeySpec> _keys;
	std::vector<ImRect> _keyRects;
	int _hoveredKey{-1};
	// 0: Height()
	float _height{0.0f};
};

} // namespace bevel
