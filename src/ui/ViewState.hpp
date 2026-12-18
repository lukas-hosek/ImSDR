// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "ui/DisplayPopover.hpp"
#include "ui/Sidebar.hpp"
#include "ui/SpectrumView.hpp"

#include <expected>
#include <string>
#include <string_view>

namespace ui
{

// How the user has set up the main view, which the session keeps
struct ViewState
{
	std::string theme; // its name
	DisplaySettings display;
	float minDb = SpectrumViewSettings().minDb;
	float maxDb = SpectrumViewSettings().maxDb;
	float spectrumShare = SpectrumViewSettings().spectrumShare;
	SidebarState sidebar;
};

std::string ViewStateToJson(const ViewState& state);
// What is missing has its default
std::expected<ViewState, std::string> ViewStateFromJson(std::string_view json);

} // namespace ui
