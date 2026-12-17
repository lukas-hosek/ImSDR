// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/AutomaticGain.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace dsp
{

// Noise without any signal shouldn't be amplified without end
constexpr float kMaxAutomaticGain = 1e5f;

void AutomaticGain::SetRecovery(double seconds)
{
	if (seconds == _recovery)
		return;
	_recovery = seconds;
	_decay = seconds > 0 ? static_cast<float>(std::exp(-static_cast<double>(kPieceSamples) / (seconds * _sampleRate)))
						 : 1;
}

void AutomaticGain::Process(std::span<float> audio, std::span<const float> levels)
{
	assert(audio.size() == levels.size());
	for (size_t i = 0; i < audio.size(); ++i)
	{
		_loudest = std::max(_loudest, levels[i]);
		std::swap(audio[i], _delayed[_position]);
		audio[i] *= _gain;
		_gain += _gainStep;
		++_position;
		if (_position % kPieceSamples == 0)
			FinishPiece();
	}
}

void AutomaticGain::FinishPiece()
{
	const float lastLevel = _level;
	if (_recovery > 0)
		_level = std::max({_loudest, _level * _decay, kTarget / kMaxAutomaticGain});
	_loudest = 0;
	_position %= _delayed.size();
	// The piece before this one comes out next. Where the two meet, the gain has to be low enough for both.
	const float wantedGain = kTarget / std::max(lastLevel, _level);
	_gainStep = (wantedGain - _gain) / static_cast<float>(kPieceSamples);
}

void AutomaticGain::Reset()
{
	_delayed = {};
	_position = 0;
	_loudest = 0;
	if (_recovery > 0)
		_level = 0;
}

} // namespace dsp
