// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"

#include <chrono>
#include <imgui.h>
#include <imgui_bevel/ThemePicker.hpp>
#include <string>

namespace ui
{

// The line at the bottom: what the source is, how well ImSDR keeps up, and the key for the theme
class StatusBar final
{
public:
	StatusBar();

	static float Height();
	// An error replaces the source's description
	void Render(ImVec2 position, float width, const engine::Receiver& receiver, const std::string& error);

private:
	void MeasureCpuLoad();
	void RenderThemeKey(const ImRect& bar);

	std::chrono::steady_clock::time_point _measuredAt;
	std::chrono::nanoseconds _measuredCpuTime;
	int _cpuPercent = 0; // of one core

	bevel::ThemePicker _themePicker{"theme"};
	size_t _themeIndex = 0;
};

} // namespace ui
