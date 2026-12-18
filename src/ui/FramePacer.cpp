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
	if (refreshesPerFrame > 1 && now < _nextFrame - period / 2)
		return false;
	_nextFrame = now + period * refreshesPerFrame;
	return true;
}

FramePacer::Clock::duration FramePacer::TimeToWait(Clock::time_point now, float refreshRate) const
{
	const Clock::duration period = RefreshPeriod(refreshRate);
	return std::clamp(_nextFrame - period / 2 - now, Clock::duration::zero(), period);
}

} // namespace ui
