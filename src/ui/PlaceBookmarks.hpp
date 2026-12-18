// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/BookmarkStore.hpp"
#include "engine/Receiver.hpp"
#include "ui/BookmarkPopover.hpp"

#include <filesystem>
#include <imgui_internal.h>
#include <vector>

namespace ui
{

// The bookmarks of places in the recording that is played: their keys in the transport bar with the list, and the
// marks on the time line
class PlaceBookmarks final
{
public:
	PlaceBookmarks(engine::Receiver& receiver, engine::BookmarkStore& store);

	[[nodiscard]] float KeysWidth() const { return _popover.KeysWidth(); } // in the current font
	// The keys at the cursor, for a source that plays files. The list stands on the bottom of the area.
	void Render(const ImRect& popoverArea);
	// Seconds from the start of the recording
	[[nodiscard]] std::vector<double> Times() const;

private:
	void Handle(const bevel::EditableListAction& action);

	engine::Receiver& _receiver;
	engine::BookmarkStore& _store;
	BookmarkPopover _popover;
	std::filesystem::path _recording; // whose places the list shows
};

} // namespace ui
