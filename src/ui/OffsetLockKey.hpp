// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"

#include <imgui_bevel/KeyGroup.hpp>

namespace ui
{

// The key beside the dial of the selected module that locks the radios and the slice to the SDR's centre
class OffsetLockKey final
{
public:
	explicit OffsetLockKey(engine::Receiver& receiver);

	// At the cursor
	void Render();

private:
	engine::Receiver& _receiver;
	bevel::KeyGroup _key;
};

} // namespace ui
