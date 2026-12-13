// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "KeyGroup.hpp"
#include "ThemeRegistry.hpp"
#include <cstddef>
#include <imgui.h>
#include <imgui_internal.h>
#include <string>

namespace bevel
{

// A key with a contrast icon, in a trough of its own, that opens a list of the registered themes (Themes()): each by
// name beside a sample key latched on in that theme. The list hangs under the key, or stands over it when there is no
// room below. Put it last on the right of a toolbar, so it never reads as one of the tool's own keys.
//
// The picker paints; it does not switch. The caller owns the current theme and applies the one picked (ApplyTheme),
// so it can also save the choice. Sized in the current font, like a KeyGroup.
class ThemePicker
{
public:
	// id must be unique within the window
	explicit ThemePicker(std::string id);

	// At the cursor. current is the index of the current theme in Themes(). Returns the index of the theme picked
	// this frame, or -1.
	int Render(size_t current);

	[[nodiscard]] float Width() const { return _key.Width(); }
	[[nodiscard]] static float Height() { return KeyGroup::Height(); }
	// See KeyGroup::SetHeight: a smaller key, such as one that fits a status line
	void SetHeight(float height) noexcept { _key.SetHeight(height); }

	// As of the last Render, for a tooltip
	[[nodiscard]] bool IsHovered() const noexcept { return _key.HoveredKey() == 0; }

	// The key's icon: a contrast circle with its left half filled, sized to the key. Use it for nothing else.
	static void PaintContrastIcon(ImDrawList* draw, const ImRect& key, ImU32 color);

private:
	// The open list, its right edge on troughRight; returns the picked theme or -1
	int RenderList(float troughRight, const ImRect& key, size_t current);
	[[nodiscard]] static float ListWidth();
	[[nodiscard]] static float ListHeight();
	[[nodiscard]] static float SampleWidth();
	// A trough holding one key latched on, painted in theme's palette
	static void DrawSample(ImDrawList* draw, ImVec2 origin, const Theme& theme);

	std::string _id;
	KeyGroup _key;
};

} // namespace bevel
