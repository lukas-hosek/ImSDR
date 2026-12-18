// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"
#include "modules/panels/IPanelHost.hpp"
#include "ui/ModuleWindow.hpp"

#include <imgui.h>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/Popover.hpp>
#include <imgui_bevel/Rail.hpp>
#include <imgui_bevel/SidePanel.hpp>
#include <imgui_bevel/Splitter.hpp>
#include <memory>
#include <vector>

namespace ui
{

// The column of windows with the settings of the modules: first the active source, then the demodulators, which can be
// added and removed there. Folded, it is a rail of keys that fly the windows out.
class Sidebar final
{
public:
	Sidebar(const modules::ModuleRegistry& registry, const modules::PanelRegistry& panels, modules::IPanelHost& host,
		engine::Receiver& receiver);

	// In screen px, with the splitter or the gap right of it: where the view begins
	[[nodiscard]] float Width() const;
	// At the cursor. Popovers open at the left edge of their area, which is what lies right of the sidebar.
	void Render(float height, const ImRect& popoverArea);

private:
	void FollowModules();
	void RenderColumn(float height, const ImRect& popoverArea);
	void RenderRail(float height, const ImRect& popoverArea);
	// The kinds of demodulator, to add one. anchor is the key that opened it.
	void RenderAddList(const ImRect& area, ImVec2 anchor);
	// Its window goes first, as it refers to the module
	void Remove(const ModuleWindow& window);
	// The source's window, if it has one, then those of the demodulators
	[[nodiscard]] std::vector<ModuleWindow*> Windows() const;

	const modules::ModuleRegistry& _registry;
	const modules::PanelRegistry& _panels;
	modules::IPanelHost& _host;
	engine::Receiver& _receiver;
	std::unique_ptr<ModuleWindow> _sourceWindow;
	std::vector<std::unique_ptr<ModuleWindow>> _demodulatorWindows; // in the order of the demodulators
	const ModuleWindow* _addedWindow = nullptr; // scrolled into view once
	ModuleWindow* _flownOutWindow = nullptr; // beside the rail

	bool _isFolded = false;
	float _width; // of the column, at 1x scale
	bevel::SidePanel _column{"column"};
	bevel::KeyGroup _addKey; // in the heading over the demodulators
	bevel::Splitter _splitter{"splitter", bevel::SplitAxis::Vertical};
	bevel::Rail _rail{"rail"};
	bevel::KeyGroup _railWindowKeys{"windows", {}}; // one for each window
	bevel::KeyGroup _railAddKey;
	bevel::Popover _addList;
};

} // namespace ui
