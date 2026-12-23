// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <filesystem>
#include <imgui_bevel/Popover.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <imgui_internal.h>
#include <string>

namespace ui
{

// Why a file that the user picked can't be played. It stands in the middle of the window, in front of everything else,
// until the user closes it.
class OpenRefusedDialog final
{
public:
	OpenRefusedDialog();

	// From the next Render() on. The reason is whole sentences for the user.
	void Show(const std::filesystem::path& file, std::string reason);
	// In every frame, in the same window
	void Render(const ImRect& area);

private:
	bevel::Popover _dialog;
	bevel::PushButton _okKey{"OK"};
	bool _isToOpen = false;
	std::string _fileName;
	std::string _reason;
};

} // namespace ui
