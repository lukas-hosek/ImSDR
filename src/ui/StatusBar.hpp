// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"
#include "ui/HealthTooltip.hpp"

#include <chrono>
#include <imgui.h>
#include <imgui_bevel/ThemePicker.hpp>
#include <string>
#include <string_view>

namespace ui
{

// The line at the bottom: what the source is, how well ImSDR keeps up, and the key for the theme
class StatusBar final
{
public:
	StatusBar();

	static float Height();
	// An error replaces the source's description. The tooltip of Buffer and Dropped sits on the bottom edge of the
	// area, with the spectrum's queue apart from the modules'.
	void Render(ImVec2 position, float width, const engine::Receiver& receiver, const dsp::QueueHealth& spectrum,
		const std::string& error, const ImRect& tooltipArea);

	// The bar has the theme, because the user picks it there
	[[nodiscard]] const std::string& ThemeName() const;
	// Keeps the current one if there is none with this name
	void SetTheme(std::string_view name);

private:
	void MeasureCpuLoad();
	void RenderHealthTooltip(const engine::Receiver& receiver, const dsp::QueueHealth& spectrum,
		const ImRect& tooltipArea, ImVec2 anchor);
	void RenderThemeKey(const ImRect& bar);

	std::chrono::steady_clock::time_point _measuredAt;
	std::chrono::nanoseconds _measuredCpuTime;
	int _cpuPercent = 0; // of one core

	HealthTooltip _healthTooltip;

	bevel::ThemePicker _themePicker{"theme"};
	size_t _themeIndex = 0;
};

} // namespace ui
