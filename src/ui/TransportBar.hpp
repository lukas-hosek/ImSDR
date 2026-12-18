// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/BookmarkStore.hpp"
#include "engine/Receiver.hpp"
#include "ui/PlaceBookmarks.hpp"

#include <imgui.h>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/ScrubBar.hpp>
#include <optional>

namespace ui
{

// Under the waterfall while the source plays files: back to the start, Play and Stop, the position on the time line,
// the length, the bookmarks, and the way back to the SDR
class TransportBar final
{
public:
	TransportBar(engine::Receiver& receiver, engine::BookmarkStore& bookmarks);

	[[nodiscard]] static float Height(); // in screen px
	// At the cursor, as wide as given. The eject key goes back to the given SDR, and is greyed out without one. The
	// list of bookmarks stands on the bottom of the area, which should end above the bar.
	void Render(float width, const std::optional<engine::SourceId>& sdr, const ImRect& popoverArea);

private:
	enum PlayKey
	{
		kToStartKey,
		kPlayKey,
		kStopKey,
	};

	void RenderPlayKeys(modules::ITransport* transport);
	void RenderEjectKey(const std::optional<engine::SourceId>& sdr);

	engine::Receiver& _receiver;
	bevel::KeyGroup _playKeys;
	bevel::ScrubBar _scrubBar{"scrub"};
	PlaceBookmarks _bookmarks;
	bevel::KeyGroup _ejectKey;
};

} // namespace ui
