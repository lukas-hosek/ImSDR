// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ViewState.hpp"

#include "modules/SettingsJson.hpp"
#include "ui/WaterfallPalette.hpp"

#include <algorithm>
#include <span>

template <>
struct glz::meta<dsp::WindowFunction>
{
	using enum dsp::WindowFunction;
	static constexpr auto value = glz::enumerate("hann", Hann, "blackmanHarris", BlackmanHarris, "flatTop", FlatTop);
};

namespace ui
{

// As in the file
struct SavedView
{
	int version = 1;
	std::string theme;
	LiveSpectrumSettings spectrum;
	std::string palette; // by name, because others may come before it
	int refreshesPerFrame = DisplaySettings().refreshesPerFrame;
	float minDb = ViewState().minDb;
	float maxDb = ViewState().maxDb;
	float spectrumShare = ViewState().spectrumShare;
	SidebarState sidebar;
};

static int FindPalette(std::string_view name)
{
	const std::span<const WaterfallPalette> palettes = WaterfallPalettes();
	const auto found = std::ranges::find(palettes, name, &WaterfallPalette::name);
	return found != palettes.end() ? static_cast<int>(found - palettes.begin()) : DisplaySettings().palette;
}

std::string ViewStateToJson(const ViewState& state)
{
	return modules::SettingsToJson(SavedView{
		.theme = state.theme,
		.spectrum = state.display.spectrum,
		.palette = WaterfallPalettes()[static_cast<size_t>(state.display.palette)].name,
		.refreshesPerFrame = state.display.refreshesPerFrame,
		.minDb = state.minDb,
		.maxDb = state.maxDb,
		.spectrumShare = state.spectrumShare,
		.sidebar = state.sidebar,
	});
}

std::expected<ViewState, std::string> ViewStateFromJson(std::string_view json)
{
	return modules::SettingsFromJson<SavedView>(json).transform([](const SavedView& saved)
	{
		return ViewState{
			.theme = saved.theme,
			.display = {saved.spectrum, FindPalette(saved.palette), saved.refreshesPerFrame},
			.minDb = saved.minDb,
			.maxDb = saved.maxDb,
			.spectrumShare = saved.spectrumShare,
			.sidebar = saved.sidebar,
		};
	});
}

} // namespace ui
