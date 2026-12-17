// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <optional>

namespace dsp
{

// Decides from the strength of a signal whether it is worth listening to
class Squelch final
{
public:
	// In dB of the full scale. Without one it is always open.
	void SetThreshold(std::optional<float> db) { _threshold = db; }
	// How long the signal may be too weak before it closes. Speech has gaps, and in SSB there is no signal in them.
	void SetHold(double seconds) { _hold = seconds; }

	// power: the average over the last so many seconds, where 1 is a carrier at full scale. Returns whether it is open.
	bool Update(float power, double seconds);
	// For another signal: closed until there is one
	void Reset();

private:
	std::optional<float> _threshold;
	double _hold = 0;
	double _level = -200; // dB, smoothed
	double _missing = 0; // seconds since the signal was last strong enough
	bool _isOpen = false;
};

} // namespace dsp
