// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "Palette.hpp"
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace bevel
{

// A colour theme the user can pick: a name to show, its palette, and whether its background is light. Apps read
// isLight (also as GetStyle().isLight) to choose their own colours, such as a chart's, for the background.
struct Theme
{
	std::string name;
	Palette palette;
	bool isLight = false;
};

// Adds a theme to the list a ThemePicker shows and returns its index. A theme named like one already registered
// replaces it in place and keeps its index. Register at startup, before rendering: a registration may invalidate the
// span Themes() returned. The library registers its own (Navy, Crimson, hax0r, Frost, Bone, Daylight) the same way,
// first.
size_t RegisterTheme(Theme theme);

// Every registered theme, in registration order
[[nodiscard]] std::span<const Theme> Themes();

// The registered theme with this name, ignoring case, or nullptr
[[nodiscard]] const Theme* FindTheme(std::string_view name);

// Switches to theme: sets GetStyle().colors and GetStyle().isLight, then ImGui's own colours (ApplyImGuiColors)
void ApplyTheme(const Theme& theme);

} // namespace bevel
