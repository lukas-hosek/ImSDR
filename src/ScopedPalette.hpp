// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "imgui_bevel/Style.hpp"

namespace bevel::detail
{

// Paints with another palette for the lifetime of the object, such as a theme's sample in a list. The painters read
// GetStyle().colors, so swapping it reuses them unchanged.
class ScopedPalette
{
public:
	explicit ScopedPalette(const Palette& palette) : _saved(GetStyle().colors) { GetStyle().colors = palette; }
	~ScopedPalette() { GetStyle().colors = _saved; }
	ScopedPalette(const ScopedPalette&) = delete;
	ScopedPalette& operator=(const ScopedPalette&) = delete;

private:
	Palette _saved;
};

} // namespace bevel::detail
