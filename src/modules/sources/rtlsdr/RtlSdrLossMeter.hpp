// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace modules
{

// Finds lost samples by the clock, as an RTL-SDR doesn't report them: after a loss, all data comes later than its rate
// says. Delays on the way do that too, but only for a while, so what counts is the most punctual transfer in a window
// of time. Losses of less than a millisecond go unnoticed.
class RtlSdrLossMeter final
{
public:
	using TimePoint = std::chrono::steady_clock::time_point;

	explicit RtlSdrLossMeter(double sampleRate) : _sampleRate(sampleRate) {}

	// For each transfer, as it arrives. Returns how many samples were lost, about 0.75 s after it happened: only then
	// is it certain that they aren't just late.
	uint64_t Add(TimePoint time, int sampleCount);

private:
	double _sampleRate;
	std::optional<TimePoint> _begin; // when the first transfer arrived
	TimePoint _windowEnd;
	uint64_t _sampleCount = 0; // since then, with the lost ones

	// In seconds against the first transfer
	std::optional<double> _leastDelay; // in this window
	std::optional<double> _usualDelay; // follows the clocks, which never agree exactly
	double _newDelay = 0; // while windows are later than usual
	int _lateWindowCount = 0;
};

} // namespace modules
