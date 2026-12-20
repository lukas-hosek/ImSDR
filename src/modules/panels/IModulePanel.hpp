// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui_bevel/KeyGroup.hpp>
#include <string>

namespace modules
{

// The UI of one module: its window in the sidebar, and the popover with the settings that are rarely changed.
// It draws the module's own controls, the sidebar everything that all modules share.
class IModulePanel
{
public:
	virtual ~IModulePanel() = default;

	virtual std::string Title() const = 0; // "RADIO 1"
	virtual std::string Summary() const = 0; // shown while collapsed
	virtual bevel::IconPainter RailIcon() const = 0; // its key in the folded sidebar
	virtual void DrawBody() = 0;
	// Whether the body tells the time, the state and the error of the module's recording. Otherwise the header does.
	virtual bool ShowsRecording() const { return false; }
	virtual bool HasSettings() const { return false; } // whether the header has a cog
	virtual void DrawSettings() {} // the content of the cog's popover
};

// Where the controls of a panel begin, right of their labels, in its window and in its settings popover. At 1x scale,
// from the window's edge: its border and padding, and then the width of the labels on the plates.
constexpr float kPanelControlColumn = 11.0f + 84.0f;
constexpr float kSettingsControlColumn = 14.0f + 110.0f;
// Above and below a rule, on top of the form's spacing
constexpr float kPanelRuleMargin = 3.0f;
constexpr float kSettingsRuleMargin = 4.0f;

} // namespace modules
