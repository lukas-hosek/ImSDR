// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "KeyGroup.hpp"
#include <cstdint>
#include <string>

namespace bevel
{

// A SidePanel folded to a narrow strip of icon keys, such as one key for each of its windows, which flies the window
// out as a Popover beside the strip. Raised like a docked window. Its keys are sized in the current font.
class Rail
{
public:
	// id must be unique within the window around it
	explicit Rail(std::string id);

	// In screen px
	[[nodiscard]] static float Width();

	// At the cursor, Width() wide and height tall, with the key that unfolds it at the top. The user's click on it sets
	// isFolded to false. Then add the keys, and call End.
	void Begin(float height, bool& isFolded);
	// A trough of keys below the ones before. They must stand one above the other (KeyGroup::SetVertical). The masks
	// and the result are those of KeyGroup::Render.
	int Keys(KeyGroup& keys, uint32_t onMask = 0, uint32_t disabledMask = 0);
	// The same at the bottom of the rail, for the last trough
	int KeysAtBottom(KeyGroup& keys, uint32_t onMask = 0, uint32_t disabledMask = 0);
	void End();

private:
	std::string _id;
	KeyGroup _unfoldKey;
};

} // namespace bevel
