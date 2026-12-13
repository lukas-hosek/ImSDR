// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "KeyGroup.hpp"
#include <cstdint>
#include <span>
#include <string>

namespace bevel
{

// A row of keys in a trough of which exactly one is on, such as a choice of view or of units. The caller owns the
// selection (single source of truth) and passes it in each frame. Sized in the current font.
class SegmentedControl
{
public:
	// id must be unique within the window
	SegmentedControl(std::string id, std::span<const char* const> labels);

	// Selects the clicked segment in selectedIndex; returns true when it changed. Bit i of disabledMask greys out
	// segment i: it can't be hovered or clicked.
	bool Render(int& selectedIndex, uint32_t disabledMask = 0);

	// So a caller can right-align it
	[[nodiscard]] float Width() const { return _keys.Width(); }
	// So other toolbar controls can match it
	[[nodiscard]] static float Height() { return KeyGroup::Height(); }

private:
	KeyGroup _keys;
};

} // namespace bevel
