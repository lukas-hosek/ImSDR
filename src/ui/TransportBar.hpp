// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"

#include <imgui.h>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/ScrubBar.hpp>
#include <optional>

namespace ui
{

// Under the waterfall while the source plays files: back to the start, Play and Stop, the position on the time line,
// the length, and the way back to the SDR
class TransportBar final
{
public:
	explicit TransportBar(engine::Receiver& receiver);

	[[nodiscard]] static float Height(); // in screen px
	// At the cursor, as wide as given. The eject key goes back to the given SDR, and is greyed out without one.
	void Render(float width, const std::optional<engine::SourceId>& sdr);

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
	bevel::KeyGroup _ejectKey;
};

} // namespace ui
