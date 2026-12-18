// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "ui/LiveSpectrum.hpp"

#include <imgui.h>
#include <imgui_bevel/ComboBox.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/Popover.hpp>
#include <imgui_internal.h>
#include <vector>

namespace ui
{

// What the Display popover sets
struct DisplaySettings
{
	LiveSpectrumSettings spectrum;
	int palette = 0; // of WaterfallPalettes()
	int refreshesPerFrame = 1; // of the display, that each frame waits; 1 is vsync

	// What the popover doesn't offer gets its default. For settings from a file, which may be damaged.
	void Validate();

	bool operator==(const DisplaySettings&) const = default;
};

// What the popover tells about the settings
struct DisplayFacts
{
	double sampleRate = 0; // Hz, of the spectrum; 0 while there is none
	float refreshRate = 60; // Hz, of the display
	float waterfallRows = 0; // on the screen
};

// The key at the right end of the top bar, and its popover with the settings of the spectrum, the waterfall and the
// frame cap
class DisplayPopover final
{
public:
	DisplayPopover();

	// The key at the cursor. The popover stays inside the area, which has to be below the key.
	void Render(const ImRect& popoverArea, DisplaySettings& settings, const DisplayFacts& facts);
	// In the current font
	[[nodiscard]] float KeyWidth() const { return _key.Width(); }

private:
	void RenderSpectrum(LiveSpectrumSettings& settings, double sampleRate);
	void RenderWaterfall(DisplaySettings& settings, const DisplayFacts& facts);
	void RenderFrameCap(int& refreshesPerFrame, float refreshRate);

	bevel::KeyGroup _key;
	bevel::Popover _popover;
	bevel::ComboBox _sizeList{"bins"};
	std::vector<bevel::ComboOption> _sizeOptions;
	bevel::ComboBox _windowList{"window"};
	std::vector<bevel::ComboOption> _windowOptions;
	bevel::KeyGroup _averagingKeys;
	bevel::KeyGroup _lineRateKeys;
	bevel::ComboBox _paletteList{"palette"};
	std::vector<bevel::ComboOption> _paletteOptions;
	bevel::KeyGroup _speedKeys;
	bevel::KeyGroup _frameCapKeys;
	float _frameCapRefreshRate = 0; // that the frame cap's keys are labelled for
};

} // namespace ui
