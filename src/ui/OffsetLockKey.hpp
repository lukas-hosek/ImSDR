// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"
#include "ui/SpectrumNavigation.hpp"

#include <imgui_bevel/KeyGroup.hpp>
#include <optional>

namespace ui
{

// The key beside the dial of the selected module that locks the radios and the slice to the SDR's centre
class OffsetLockKey final
{
public:
	explicit OffsetLockKey(engine::Receiver& receiver);

	// At the cursor
	void Render();
	// While the lock is on, dragging the span lands the selected module on its own grid. None if it has no band: the
	// source, and the recorder while it takes the whole span.
	[[nodiscard]] std::optional<SpanGrid> DragGrid() const;

private:
	engine::Receiver& _receiver;
	bevel::KeyGroup _key;
};

} // namespace ui
