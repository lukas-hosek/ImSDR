// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IRecordable.hpp"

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
	// Both stand in the header, unless they are empty. The warning, "span too narrow", is in the warning colour. The
	// summary is in italics, only while the window is folded and has neither a warning nor a recording to show.
	virtual std::string Warning() const { return {}; }
	virtual std::string Summary() const { return {}; }
	// The header's text for one that is armed, is going on or is being finished: "armed", "03:41 · 4.4 GB"
	virtual std::string DescribeRecording(const RecordingStatus& recording) const;
	virtual bevel::IconPainter RailIcon() const = 0; // its key in the folded sidebar
	virtual bool HasNumber() const { return true; } // whether that key shows the number of a demodulator
	virtual void DrawBody() = 0;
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
