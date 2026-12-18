// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <chrono>

namespace ui
{

// Decides at which turns of the main loop a frame is drawn, so that each frame waits the same whole number of the
// display's refreshes. In between, the loop goes on turning about once per refresh, for the spectrum and the modules.
class FramePacer final
{
public:
	using Clock = std::chrono::steady_clock;

	// With one refresh per frame, vsync sets the pace, and every turn draws. Without a monitor nothing holds the loop up
	// as it presents a frame, so then this does, at up to two frames per refresh.
	[[nodiscard]] bool IsTimeToDraw(Clock::time_point now, float refreshRate, int refreshesPerFrame);
	// How long a turn that didn't draw may sleep, unless an event comes first
	[[nodiscard]] Clock::duration TimeToWait(Clock::time_point now, float refreshRate) const;

private:
	Clock::time_point _lastFrame = Clock::time_point::min();
	Clock::time_point _earliestFrame; // the next one
};

} // namespace ui
