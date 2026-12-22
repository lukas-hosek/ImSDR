// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/ThemeRegistry.hpp"
#include "imgui_bevel/Style.hpp"
#include "imgui_bevel/Themes.hpp"
#include <algorithm>
#include <cctype>
#include <vector>

namespace bevel
{

namespace
{

bool SameName(std::string_view first, std::string_view second)
{
	return std::ranges::equal(first, second,
		[](unsigned char a, unsigned char b)
		{
			return std::tolower(a) == std::tolower(b);
		});
}

// Registered through RegisterTheme like an app's own themes, so they follow the same rules. The dark ones come first.
void RegisterBuiltInThemes()
{
	RegisterTheme({"Navy", themes::Navy, false});
	RegisterTheme({"Crimson", themes::Crimson, false});
	RegisterTheme({"hax0r", themes::Hax0r, false});
	RegisterTheme({"Frost", themes::Frost, true});
	RegisterTheme({"Bone", themes::Bone, true});
	RegisterTheme({"Daylight", themes::Daylight, true});
}

std::vector<Theme>& Registry()
{
	static std::vector<Theme> themes;
	// Set before registering, as registering comes back here
	static bool builtInsRegistered = false;
	if (!builtInsRegistered)
	{
		builtInsRegistered = true;
		RegisterBuiltInThemes();
	}
	return themes;
}

} // namespace

size_t RegisterTheme(Theme theme)
{
	std::vector<Theme>& themes = Registry();
	auto existing = std::ranges::find_if(themes,
		[&theme](const Theme& registered)
		{
			return SameName(registered.name, theme.name);
		});
	if (existing != themes.end())
	{
		*existing = std::move(theme);
		return static_cast<size_t>(existing - themes.begin());
	}
	themes.push_back(std::move(theme));
	return themes.size() - 1;
}

std::span<const Theme> Themes() { return Registry(); }

const Theme* FindTheme(std::string_view name)
{
	for (const Theme& theme : Registry())
	{
		if (SameName(theme.name, name))
			return &theme;
	}
	return nullptr;
}

void ApplyTheme(const Theme& theme)
{
	Style& style = GetStyle();
	style.colors = theme.palette;
	style.isLight = theme.isLight;
	ApplyImGuiColors(theme.palette, theme.isLight);
}

} // namespace bevel
