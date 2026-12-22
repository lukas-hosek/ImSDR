// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrLossMeter.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace modules
{

constexpr auto kLossWindow = std::chrono::milliseconds(250);
constexpr double kLeastLoss = 1e-3; // seconds
constexpr int kLateWindowsUntilLoss = 3;

uint64_t RtlSdrLossMeter::Add(TimePoint time, int sampleCount)
{
	if (!_begin)
	{
		_begin = time;
		_windowEnd = time + kLossWindow;
	}
	_sampleCount += static_cast<uint64_t>(sampleCount);
	const std::chrono::duration<double> elapsed = time - *_begin;
	const double delay = elapsed.count() - static_cast<double>(_sampleCount) / _sampleRate;
	_leastDelay = std::min(delay, _leastDelay.value_or(delay));
	if (time < _windowEnd)
		return 0;

	_windowEnd = time + kLossWindow;
	const double windowDelay = *std::exchange(_leastDelay, std::nullopt);
	if (!_usualDelay || windowDelay < *_usualDelay + kLeastLoss)
	{
		_usualDelay = windowDelay;
		_lateWindowCount = 0;
		return 0;
	}
	_newDelay = _lateWindowCount == 0 ? windowDelay : std::min(_newDelay, windowDelay);
	if (++_lateWindowCount < kLateWindowsUntilLoss)
		return 0;
	_lateWindowCount = 0;
	const uint64_t lostCount = static_cast<uint64_t>(std::llround((_newDelay - *_usualDelay) * _sampleRate));
	_sampleCount += lostCount;
	return lostCount;
}

} // namespace modules
