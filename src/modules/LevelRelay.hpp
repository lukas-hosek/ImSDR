// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/SignalLevel.hpp"

#include <atomic>

namespace modules
{

// Hands the level of a signal from a processing thread to the main thread, for a meter
class LevelRelay final
{
public:
	// Processing thread
	void Report(const dsp::SignalLevel& level)
	{
		_power.store(level.power, std::memory_order_relaxed);
		// The main thread may set it back to zero at the same time
		float highest = _peak.load(std::memory_order_relaxed);
		while (level.peak > highest && !_peak.compare_exchange_weak(highest, level.peak, std::memory_order_relaxed))
			;
	}

	void Clear()
	{
		_power.store(0, std::memory_order_relaxed);
		_peak.store(0, std::memory_order_relaxed);
	}

	// Main thread: the latest power, and the highest peak since the last call
	dsp::SignalLevel Take()
	{
		const float power = _power.load(std::memory_order_relaxed);
		return {.power = power, .peak = _peak.exchange(0, std::memory_order_relaxed)};
	}

private:
	std::atomic<float> _power = 0;
	std::atomic<float> _peak = 0;
};

} // namespace modules
