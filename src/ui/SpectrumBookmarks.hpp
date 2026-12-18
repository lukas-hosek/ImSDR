// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/BookmarkStore.hpp"
#include "engine/Receiver.hpp"
#include "ui/BookmarkPopover.hpp"
#include "ui/BookmarkTags.hpp"

#include <imgui_internal.h>
#include <vector>

namespace ui
{

// The bookmarks of signals: their keys in the top bar with the list, and what the spectrum shows of them
class SpectrumBookmarks final
{
public:
	SpectrumBookmarks(engine::Receiver& receiver, engine::BookmarkStore& store);

	[[nodiscard]] float KeysWidth() const { return _popover.KeysWidth(); } // in the current font
	// The keys at the cursor. The list hangs down from the top of the area.
	void Render(const ImRect& popoverArea);

	// In the order of the store's signals
	[[nodiscard]] std::vector<BookmarkTag> Tags() const;
	void Apply(size_t index);

private:
	[[nodiscard]] std::vector<bevel::EditableRow> Rows() const;

	engine::Receiver& _receiver;
	engine::BookmarkStore& _store;
	BookmarkPopover _popover;
};

} // namespace ui
