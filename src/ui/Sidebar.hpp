// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"
#include "ui/ModuleWindow.hpp"

#include <imgui.h>
#include <memory>
#include <vector>

namespace ui
{

// The column of windows with the settings of the modules: first the active source, then the demodulators
class Sidebar final
{
public:
	Sidebar(const modules::PanelRegistry& panels, engine::Receiver& receiver) : _panels(panels), _receiver(receiver) {}

	static float Width();
	// At the cursor. Popovers open at the left edge of their area, which is what lies right of the sidebar.
	void Render(float height, const ImRect& popoverArea);

private:
	void FollowModules();

	const modules::PanelRegistry& _panels;
	engine::Receiver& _receiver;
	std::vector<std::unique_ptr<ModuleWindow>> _windows; // in the order of the modules
};

} // namespace ui
