// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Squelch.hpp"

#include "base/Decibels.hpp"

#include <cmath>

namespace dsp
{

constexpr double kSquelchSmoothing = 0.01; // seconds
// Of no signal at all
constexpr double kSquelchSilence = -200; // dB
// So that a signal right at the threshold doesn't open and close it all the time
constexpr float kSquelchHysteresis = 3; // dB

bool Squelch::Update(float power, double seconds)
{
	// In dB, so that the end of a strong signal is noticed as soon as that of a weak one
	const double level = std::max(kSquelchSilence, base::PowerToDb(static_cast<double>(power)));
	_level += (1 - std::exp(-seconds / kSquelchSmoothing)) * (level - _level);
	if (!_threshold)
	{
		_isOpen = true;
		_missing = 0;
		return true;
	}
	if (_level >= *_threshold)
		_isOpen = true;
	_missing = _level >= *_threshold - kSquelchHysteresis ? 0 : _missing + seconds;
	if (_missing > _hold)
		_isOpen = false;
	return _isOpen;
}

void Squelch::Reset()
{
	_level = kSquelchSilence;
	_missing = 0;
	_isOpen = false;
}

} // namespace dsp
