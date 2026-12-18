// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/panels/PanelRegistry.hpp"

#include <imgui.h>
#include <imgui_bevel/DockWindow.hpp>
#include <imgui_bevel/Popover.hpp>

namespace ui
{

// The window of one module in the sidebar: what all modules share, around the module's own panel
class ModuleWindow final
{
public:
	// The window, with its panel, has to be destroyed before the module
	ModuleWindow(const modules::IModule& module, std::unique_ptr<modules::IModulePanel> panel);

	const modules::IModule& Module() const { return _module; }
	bool BelongsTo(const modules::IModule& module) const { return &_module == &module; }

	// At the cursor, across the width that is left there. The popover opens at the left edge of its area.
	// Returns whether the user clicked its header, to select its module.
	[[nodiscard]] bool Render(const ImRect& popoverArea, bool isSelected);

private:
	const modules::IModule& _module;
	const std::unique_ptr<modules::IModulePanel> _panel;
	bevel::DockWindow _window;
	bevel::Popover _settings;
	bool _isOpen = true;
};

} // namespace ui
