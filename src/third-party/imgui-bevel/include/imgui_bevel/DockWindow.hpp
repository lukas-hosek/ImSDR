// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include "KeyGroup.hpp"
#include <cstdint>
#include <imgui.h>
#include <imgui_internal.h>
#include <string>
#include <vector>

namespace bevel
{

// A small window docked beside the main content, such as one of several in a sidebar. It is raised like a popover, but
// with no shadow, and is as tall as its content, which is a Form. The chevron in its header folds the content away;
// the header then shows a summary in its place. A summary that is news shows while the window is open too. It can also
// fly out of a Rail, as a popover that looks the same.
class DockWindow
{
public:
	// How the summary reads: set apart in italics, only while the window is folded, or as news that needs to be seen,
	// such as that something runs or has failed, also while it is open
	enum class SummaryTone
	{
		Muted,
		Accent,
		Warning,
	};

	// id must be unique within the window around it. headerKeys stand at the right end of the header, such as a cog.
	explicit DockWindow(std::string id, std::vector<KeySpec> headerKeys = {});

	// At the cursor, across the width that is left there. When it returns true, fill it. Call End in any case. The
	// user's click on the chevron changes isOpen. Bit i of onMask latches header key i on. A selected window, such as
	// the one whose object the app works on, has its title in the accent colour. warningMask and
	// disabledMask are those of KeyGroup::Render.
	bool Begin(const char* title, const char* summary, bool& isOpen, uint32_t onMask = 0, bool isSelected = false,
		SummaryTone summaryTone = SummaryTone::Muted, uint32_t warningMask = 0, uint32_t disabledMask = 0);
	void End();

	// The same window in a popover, in place of Begin and End. Call them between the Begin and the End of one that has
	// PopoverMargins::DockWindow. It is always unfolded, so its header has no chevron.
	void BeginFlownOut(const char* title, const char* summary, uint32_t onMask = 0, bool isSelected = false,
		SummaryTone summaryTone = SummaryTone::Muted, uint32_t warningMask = 0, uint32_t disabledMask = 0);
	void EndFlownOut();

	// Of the ImGui window that holds it, in screen px. There is none above and below, as the header reaches the frame.
	[[nodiscard]] static ImVec2 Padding();

	// For header keys that come and go
	void SetHeaderKeys(std::vector<KeySpec> headerKeys);

	// As of the last Begin or BeginFlownOut: the header key that was clicked or -1, and where one is, for its popover
	[[nodiscard]] int ClickedKey() const noexcept { return _clickedKey; }
	// The same: whether the rest of the header was clicked, besides the chevron and the keys
	[[nodiscard]] bool IsHeaderClicked() const noexcept { return _isHeaderClicked; }
	[[nodiscard]] ImRect KeyRect(size_t index) const { return _headerKeys.KeyRect(index); }

private:
	// Along the top of the current window, and moves the cursor to the content below it. isOpen is null for a window
	// that can't be folded.
	void RenderHeader(const char* title, const char* summary, bool* isOpen, uint32_t onMask, bool isSelected,
		SummaryTone summaryTone, uint32_t warningMask, uint32_t disabledMask);
	// Draws the chevron, and folds the window when it is clicked
	static void RenderChevron(const ImRect& rect, bool& isOpen);
	void RenderTitle(const ImRect& rect, const char* title, const char* summary, bool isOpen, bool isSelected,
		SummaryTone summaryTone);
	// The margin below it
	static void EndContent();

	std::string _id;
	KeyGroup _headerKeys;
	bool _hasKeys;
	int _clickedKey{-1};
	bool _isHeaderClicked{false};
	bool _isContentShown{false};
};

} // namespace bevel
