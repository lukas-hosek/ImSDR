// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <cstdint>
#include <imgui.h>
#include <span>

namespace modules
{

// Shows the latest symbols of a digital signal as dots
class IConstellationView
{
public:
	virtual ~IConstellationView() = default;

	// Symbols that were received together, 4096 at most. The last four batches are shown, the older the fainter.
	virtual void AddBatch(std::span<const std::complex<int16_t>> symbols) = 0;
	virtual void Clear() = 0;
	// Once per frame, into a square of the window that has its top left corner at min. reach: the value of the real or
	// the imaginary part at its edges.
	virtual void Draw(ImVec2 min, float size, float reach, ImU32 color) = 0;
};

} // namespace modules
