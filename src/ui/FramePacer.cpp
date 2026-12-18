// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/FramePacer.hpp"

#include <algorithm>

namespace ui
{

static FramePacer::Clock::duration RefreshPeriod(float refreshRate)
{
	return std::chrono::duration_cast<FramePacer::Clock::duration>(std::chrono::duration<double>(1.0 / refreshRate));
}

bool FramePacer::IsTimeToDraw(Clock::time_point now, float refreshRate, int refreshesPerFrame)
{
	const Clock::duration period = RefreshPeriod(refreshRate);
	// Half a refresh early is in time: the frame waits for the next refresh anyway
	const Clock::duration shortestInterval = period * refreshesPerFrame - period / 2;
	_earliestFrame = _lastFrame + shortestInterval;
	if (now < _earliestFrame)
		return false;
	_lastFrame = now;
	_earliestFrame = now + shortestInterval;
	return true;
}

FramePacer::Clock::duration FramePacer::TimeToWait(Clock::time_point now, float refreshRate) const
{
	return std::clamp(_earliestFrame - now, Clock::duration::zero(), RefreshPeriod(refreshRate));
}

} // namespace ui
