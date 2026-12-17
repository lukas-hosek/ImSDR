// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "ui/LiveSpectrum.hpp"
#include "ui/SpectrumView.hpp"

#include <cstddef>
#include <imgui.h>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/ThemePicker.hpp>
#include <string>

namespace ui
{

// The SDR view: top bar, spectrum and waterfall, status bar
class MainView final
{
public:
	MainView(const gpu::Device& device, LiveSpectrum& spectrum);

	// Lays the view out in the given part of the window. It must not assume that this starts at 0, 0: a custom title
	// bar may come above it later.
	void Render(ImVec2 position, ImVec2 size);

private:
	void RenderTopBar();
	void RenderStatusBar();

	const gpu::Device& _device;
	LiveSpectrum& _spectrum;
	SpectrumView _spectrumView;
	bevel::KeyGroup _runKey;
	bevel::ThemePicker _themePicker{"theme"};
	size_t _themeIndex = 0;
	bool _running = false;
};

} // namespace ui
