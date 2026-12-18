// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/panels/PanelRegistry.hpp"

#include <imgui.h>
#include <imgui_bevel/DockWindow.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/Popover.hpp>
#include <string>

namespace ui
{

// What the user clicked in the header of a module's window
struct ModuleWindowClicks
{
	bool isHeaderClicked = false; // to select its module
	bool isRemoveClicked = false;
};

// The window of one module in the sidebar: what all modules share, around the module's own panel. Docked in the
// column, or flown out of the folded sidebar's rail.
class ModuleWindow final
{
public:
	// The window, with its panel, has to be destroyed before the module. A demodulator's window has a key that removes
	// it, and its key in the rail shows the demodulator's number; a source has number 0.
	ModuleWindow(const modules::IModule& module, std::unique_ptr<modules::IModulePanel> panel, int number = 0);

	const modules::IModule& Module() const { return _module; }
	bool BelongsTo(const modules::IModule& module) const { return &_module == &module; }
	std::string Title() const { return _panel->Title(); }
	bevel::KeySpec RailKey() const;

	// Docked, at the cursor, across the width that is left there. The settings open at the left edge of popoverArea.
	[[nodiscard]] ModuleWindowClicks Render(const ImRect& popoverArea, bool isSelected);

	// As a popover at the left edge of area, with its notch at anchor. Call both in the same window.
	void OpenFlyout();
	// Returns whether it is open
	bool RenderFlyout(const ImRect& area, ImVec2 anchor);

private:
	void RenderSettings(const ImRect& area, ImVec2 anchor);

	const modules::IModule& _module;
	const std::unique_ptr<modules::IModulePanel> _panel;
	const int _number;
	bevel::DockWindow _window;
	bevel::KeyGroup _flyoutKeys; // in its title row: those of the window's header, but not the one that removes it
	bevel::Popover _flyout;
	bevel::Popover _settings;
	bool _isOpen = true;
};

} // namespace ui
