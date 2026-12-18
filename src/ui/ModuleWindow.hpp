// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IRecordable.hpp"
#include "modules/panels/PanelRegistry.hpp"

#include <imgui.h>
#include <imgui_bevel/DockWindow.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/Popover.hpp>
#include <optional>
#include <string>
#include <vector>

namespace ui
{

// What the user clicked in the header of a module's window
struct ModuleWindowClicks
{
	bool isHeaderClicked = false; // to select its module
	bool isRemoveClicked = false;
};

// The window of one module in the sidebar: what all modules share, around the module's own panel. Docked in the
// column, or flown out of the folded sidebar's rail. A module that records has REC in the header.
class ModuleWindow final
{
public:
	// The window, with its panel, has to be destroyed before the module. A demodulator's window has a key that removes
	// it, and its key in the rail shows the demodulator's number; a source has number 0.
	ModuleWindow(modules::IModule& module, std::unique_ptr<modules::IModulePanel> panel, int number = 0);

	const modules::IModule& Module() const { return _module; }
	bool BelongsTo(const modules::IModule& module) const { return &_module == &module; }
	std::string Title() const { return _panel->Title(); }
	// Or folded to its header
	bool IsOpen() const { return _isOpen; }
	void SetOpen(bool isOpen) { _isOpen = isOpen; }
	// With a red dot while the module records
	bevel::KeySpec RailKey() const;

	// Docked, at the cursor, across the width that is left there. The settings open at the left edge of popoverArea.
	[[nodiscard]] ModuleWindowClicks Render(const ImRect& popoverArea, bool isSelected);

	// As a popover at the left edge of area, with its notch at anchor. Call both in the same window.
	void OpenFlyout();
	// Returns whether it is open
	bool RenderFlyout(const ImRect& area, ImVec2 anchor);

private:
	// The keys of the header and the title row, from the left. Those that the module doesn't have are -1.
	struct KeyIndexes
	{
		int record = -1;
		int settings = -1;
		int remove = -1;
	};

	// Before the window is drawn
	void FollowRecording();
	[[nodiscard]] std::vector<bevel::KeySpec> MakeKeys(bool hasRemoveKey) const;
	[[nodiscard]] uint32_t OnMask() const;
	[[nodiscard]] uint32_t WarningMask() const;
	[[nodiscard]] uint32_t DisabledMask() const;
	// What the header says while the window is folded, and how it reads
	[[nodiscard]] std::string Summary(bevel::DockWindow::SummaryTone& tone) const;
	// What the click on one of the keys does that both rows have
	void HandleClick(int key);
	void RenderSettings(const ImRect& area, ImVec2 anchor);

	modules::IModule& _module;
	const std::unique_ptr<modules::IModulePanel> _panel;
	const int _number;
	const bool _isRemovable;
	std::optional<modules::RecordingStatus> _recording; // as of this frame, none if it can't record
	bool _areKeysMade = false;
	std::optional<modules::RecordingStatus::State> _recordKeyState; // that the keys were made for
	KeyIndexes _keys;
	bevel::DockWindow _window;
	bevel::KeyGroup _flyoutKeys; // in its title row: those of the window's header, but not the one that removes it
	bevel::Popover _flyout;
	bevel::Popover _settings;
	bool _isOpen = true;
};

} // namespace ui
