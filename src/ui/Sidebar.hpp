// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"
#include "ui/ModuleWindow.hpp"

#include <imgui.h>
#include <optional>

namespace ui
{

// The column of windows with the settings of the modules. For now there is only that of the active source.
class Sidebar final
{
public:
	Sidebar(const modules::PanelRegistry& panels, engine::Receiver& receiver) : _panels(panels), _receiver(receiver) {}

	static float Width();
	// At the cursor. Popovers open at the left edge of their area, which is what lies right of the sidebar.
	void Render(float height, const ImRect& popoverArea);

private:
	void FollowSource();

	const modules::PanelRegistry& _panels;
	engine::Receiver& _receiver;
	std::optional<ModuleWindow> _sourceWindow;
};

} // namespace ui
