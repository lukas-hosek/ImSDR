// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/StreamReader.hpp"

#include <imgui.h>
#include <imgui_bevel/LevelMeter.hpp>
#include <imgui_bevel/Popover.hpp>
#include <span>
#include <string>

namespace ui
{

// How well one module keeps up. A source counts the gaps of its hardware in.
struct ModuleHealth
{
	std::string label;
	dsp::QueueHealth queue;
};

// The tooltip of the status bar's Buffer and Dropped: one row per module, and the spectrum apart below them, as it
// only skips what it can't keep up with and harms nothing else
class HealthTooltip final
{
public:
	HealthTooltip();

	// In each frame in which it shows. It sits on the bottom edge of the area, with its notch at the anchor.
	void Render(const ImRect& area, ImVec2 anchor, std::span<const ModuleHealth> moduleRows,
		const dsp::QueueHealth& spectrum);

	// "0", "1 gap, 210 ms" or "2 gaps, longest 1.6 ms": the HackRF tells only the longest of its gaps
	[[nodiscard]] static std::string DescribeGaps(const dsp::QueueHealth& queue);

private:
	enum class RowKind
	{
		Module,
		Spectrum
	};

	void RenderHeading() const;
	void RenderRow(const std::string& label, const dsp::QueueHealth& queue, RowKind kind);

	bevel::Popover _popover;
	bevel::LevelMeter _meter;
};

} // namespace ui
