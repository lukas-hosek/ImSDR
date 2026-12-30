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
#include <span>
#include <vector>

namespace ui
{

// What the user changes about the sidebar itself
struct SidebarState
{
	float width = 330; // of the column, at 1x scale
	bool isFolded = false;
	// Which of the windows are open rather than folded to their headers. A window that isn't here is open.
	bool isSourceOpen = true;
	std::vector<bool> areDemodulatorsOpen; // in their order
	bool isRecorderOpen = true;
};

// The column of windows with the settings of the modules: first the active source, then the demodulators, which can be
// added and removed there, and at the bottom the baseband recorder. Folded, it is a rail of keys that fly the windows
// out.
class Sidebar final
{
public:
	Sidebar(const modules::ModuleRegistry& registry, const modules::PanelRegistry& panels, modules::IPanelHost& host,
		engine::Receiver& receiver);

	// In screen px, with the splitter or the gap right of it: where the view begins
	[[nodiscard]] float Width() const;
	// At the cursor. Popovers open at the left edge of their area, which is what lies right of the sidebar.
	void Render(float height, const ImRect& popoverArea);

	[[nodiscard]] SidebarState GetState() const;
	void SetState(const SidebarState& state);

private:
	void FollowModules();
	void RenderColumn(float height, const ImRect& popoverArea);
	void RenderRail(float height, const ImRect& popoverArea);
	// One for each window, which it flies out
	void RenderRailKeys(bevel::KeyGroup& keys, std::span<ModuleWindow* const> windows, bool isAtBottom,
		const ImRect& popoverArea);
	// The kinds of demodulator, to add one. anchor is the key that opened it.
	void RenderAddList(const ImRect& area, ImVec2 anchor);
	// Null if its kind has no panel
	[[nodiscard]] std::unique_ptr<ModuleWindow> MakeWindow(modules::IModule& module, int number = 0) const;
	// In the column. A click on its header selects the module.
	ModuleWindowClicks RenderWindow(ModuleWindow& window, const ImRect& popoverArea);
	// Removes the demodulator whose × key was clicked in the last frame, and its window. That frame still showed the
	// images of the window, so they couldn't go right after the click.
	void RemoveClicked();
	// All but the recorder's, which stands apart: the source's window, if it has one, then those of the demodulators
	[[nodiscard]] std::vector<ModuleWindow*> UpperWindows() const;

	const modules::ModuleRegistry& _registry;
	const modules::PanelRegistry& _panels;
	modules::IPanelHost& _host;
	engine::Receiver& _receiver;
	std::unique_ptr<ModuleWindow> _sourceWindow;
	std::vector<std::unique_ptr<ModuleWindow>> _demodulatorWindows; // in the order of the demodulators
	const std::unique_ptr<ModuleWindow> _recorderWindow;
	const ModuleWindow* _addedWindow = nullptr; // scrolled into view once
	const ModuleWindow* _removedWindow = nullptr; // from the click on its × key to the next frame
	ModuleWindow* _flownOutWindow = nullptr; // beside the rail

	bool _isFolded = false;
	float _width; // of the column, at 1x scale
	bevel::SidePanel _column{"column"};
	bevel::KeyGroup _addKey; // in the heading over the demodulators
	bevel::Splitter _splitter{"splitter", bevel::SplitAxis::Vertical};
	bevel::Rail _rail{"rail"};
	bevel::KeyGroup _railWindowKeys{"windows", {}}; // one for each window above the plus key
	bevel::KeyGroup _railAddKey;
	bevel::KeyGroup _railRecorderKey{"recorder", {}};
	bevel::Popover _addList;
};

} // namespace ui
