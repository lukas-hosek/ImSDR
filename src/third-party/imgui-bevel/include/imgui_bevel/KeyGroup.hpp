// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "Bevel.hpp"
#include <cstddef>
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

// One key of a KeyGroup: a text label, a square key with an icon, or a label with an icon before it
struct KeySpec
{
	// An icon key's label only names it
	std::string label;
	IconPainter icon{nullptr};
	// Small text in the bottom right corner of an icon key, such as a number that tells keys with the same icon apart
	std::string badge{};
	// A dot in the top right corner of an icon key, in this colour, such as one that says that something records or is
	// in use. 0: none.
	ImU32 dot{0};
	// A small icon before the label of a key without icon, such as a record dot before "REC"
	IconPainter leadingIcon{nullptr};
	// What an icon key shows instead of icon while it is latched on, such as a closed padlock for an open one. Null:
	// icon in both states.
	IconPainter iconOn{nullptr};
};

// A row of keys sitting in a sunken trough, such as the segments of a SegmentedControl or a play toggle and a
// settings cog. The caller owns which keys are on and decides what a click means. Sized in the current font.
class KeyGroup
{
public:
	KeyGroup(std::string id, std::vector<KeySpec> keys);

	// Across the screen: of the row, or of the trough when the keys stand one above the other
	[[nodiscard]] float Width() const;
	// The trough's height for the current font: the font size plus room above and below. Keys that stand one above
	// the other are in a trough as wide.
	[[nodiscard]] static float Height();
	// Along the keys: the trough's width in a row, and its height where they stand one above the other
	[[nodiscard]] float TroughLength() const;

	// Replaces the keys, such as when what they stand for comes and goes
	void SetKeys(std::vector<KeySpec> keys);
	// Changes the dot of the icon key index, such as when what it stands for becomes active; 0 takes it away
	void SetDot(size_t index, ImU32 color);
	// Stands the keys one above the other, such as in a Rail
	void SetVertical(bool isVertical) noexcept { _isVertical = isVertical; }

	// Sets the trough's height in screen px, such as a line's height to fit a key into a status line; 0 (the default)
	// takes Height(). Keys get narrower with it: an icon key stays square.
	void SetHeight(float height) noexcept { _height = height; }
	// As set, or Height(). Across the trough, which is its height in a row.
	[[nodiscard]] float TroughHeight() const;

	// Draws the trough and its keys at the cursor and advances it like one widget. Bit i of onMask latches key i on;
	// bit i of disabledMask greys it out, so it can't be hovered or clicked; a greyed-out key that is on still looks
	// pressed. Bit i of warningMask paints the label and icon of key i in the warning colour, such as after what it
	// started has failed. Returns the clicked key, or -1.
	int Render(uint32_t onMask, uint32_t disabledMask = 0, uint32_t warningMask = 0);

	// As of the last Render: the key under the mouse (-1 for none), for a tooltip, and where key index was drawn
	[[nodiscard]] int HoveredKey() const noexcept { return _hoveredKey; }
	[[nodiscard]] ImRect KeyRect(size_t index) const;

private:
	[[nodiscard]] float KeyWidth(const KeySpec& key) const;
	void DrawKeyContent(ImDrawList* draw, const KeySpec& key, const ImRect& rect, KeyLook look, ImU32 color) const;
	static void DrawBadge(ImDrawList* draw, const std::string& badge, const ImRect& rect, ImU32 color);
	static void DrawDot(ImDrawList* draw, const ImRect& rect, ImU32 color, ImU32 keyFace);
	// Of an icon before a label: the icon's room, and the gap to the label
	[[nodiscard]] static float LeadingIconWidth();
	[[nodiscard]] static float LeadingIconGap();

	std::string _id;
	std::vector<KeySpec> _keys;
	std::vector<ImRect> _keyRects;
	int _hoveredKey{-1};
	// 0: Height()
	float _height{0.0f};
	bool _isVertical{false};
};

} // namespace bevel
