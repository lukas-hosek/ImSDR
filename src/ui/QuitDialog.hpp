// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"

#include <cstdint>
#include <imgui.h>
#include <imgui_bevel/LevelMeter.hpp>
#include <imgui_bevel/Popover.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <imgui_internal.h>
#include <optional>
#include <span>
#include <vector>

namespace ui
{

// While the app quits: the recordings that are still being written, and a way not to wait for them. It stands in the
// middle of the window, in front of everything else, and only if finishing them takes noticeable time.
class QuitDialog final
{
public:
	QuitDialog();

	// In every frame once the receiver is closing. True when the user doesn't want to wait any longer.
	bool Render(const ImRect& area, std::span<const engine::FinishingRecording> recordings);

private:
	void RenderRecording(const engine::FinishingRecording& recording, uint64_t mostWaiting);

	bevel::Popover _dialog;
	bevel::LevelMeter _meter;
	bevel::PushButton _quitKey{"Quit now"};
	std::optional<double> _closingSince; // in ImGui's time
	std::vector<uint64_t> _mostWaiting; // bytes of each recording that had to be written since then, for its meter
};

} // namespace ui
