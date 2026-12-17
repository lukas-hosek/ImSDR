// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace ui
{

// The waterfall's colours, from the weakest level to the strongest
struct WaterfallPalette
{
	const char* name;
	std::array<uint32_t, 6> stops; // ImGui's colours, at equal distances

	[[nodiscard]] std::array<uint32_t, 256> Colors() const;
};

// The first is the default
std::span<const WaterfallPalette> WaterfallPalettes();

} // namespace ui
