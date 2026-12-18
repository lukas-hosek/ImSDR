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
// the header then shows a summary in its place.
class DockWindow
{
public:
	// id must be unique within the window around it. headerKeys stand at the right end of the header, such as a cog.
	explicit DockWindow(std::string id, std::vector<KeySpec> headerKeys = {});

	// At the cursor, across the width that is left there. When it returns true, fill it. Call End in any case. The
	// user's click on the chevron changes isOpen. Bit i of onMask latches header key i on. A selected window, such as
	// the one whose object the app works on, has its title in the accent colour.
	bool Begin(const char* title, const char* summary, bool& isOpen, uint32_t onMask = 0, bool isSelected = false);
	void End();

	// As of the last Begin: the header key that was clicked or -1, and where one is, for its popover
	[[nodiscard]] int ClickedKey() const noexcept { return _clickedKey; }
	// As of the last Begin: whether the rest of the header was clicked, besides the chevron and the keys
	[[nodiscard]] bool IsHeaderClicked() const noexcept { return _isHeaderClicked; }
	[[nodiscard]] ImRect KeyRect(size_t index) const { return _headerKeys.KeyRect(index); }

private:
	void RenderHeader(const ImRect& header, const char* title, const char* summary, bool& isOpen, bool isSelected);

	std::string _id;
	KeyGroup _headerKeys;
	bool _hasKeys;
	int _clickedKey{-1};
	bool _isHeaderClicked{false};
	bool _isContentShown{false};
};

} // namespace bevel
