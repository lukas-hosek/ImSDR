// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>
#include <imgui.h>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/ThemePicker.hpp>
#include <string>

namespace ui
{

// The SDR view: top bar, spectrum and waterfall, status bar. So far only the frame of it, with nothing behind it.
class MainView final
{
public:
	// deviceName is shown in the status bar
	explicit MainView(std::string deviceName);

	// Lays the view out in the given part of the window. It must not assume that this starts at 0, 0: a custom title
	// bar may come above it later.
	void Render(ImVec2 position, ImVec2 size);

private:
	void RenderTopBar();
	void RenderStatusBar();

	std::string _deviceName;
	bevel::KeyGroup _runKey;
	bevel::ThemePicker _themePicker{"theme"};
	size_t _themeIndex = 0;
	bool _running = false;
};

} // namespace ui
