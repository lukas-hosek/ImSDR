// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/AutomaticGain.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace dsp
{

AutomaticGain::AutomaticGain(double sampleRate) : _sampleRate(sampleRate)
{
	SetDecay(1);
	SetMaxGain(1e5f);
}

void AutomaticGain::SetHang(double seconds)
{
	assert(seconds >= 0);
	_hangPieces = static_cast<int>(std::lround(seconds * _sampleRate / static_cast<double>(kPieceSamples)));
	_holdingPieces = std::min(_holdingPieces, _hangPieces);
}

void AutomaticGain::SetDecay(double seconds)
{
	assert(seconds > 0);
	_decay = static_cast<float>(std::exp(-static_cast<double>(kPieceSamples) / (seconds * _sampleRate)));
}

void AutomaticGain::SetMaxGain(float gain)
{
	assert(gain > 0);
	_lowestLevel = kTarget / gain;
}

void AutomaticGain::SetFixedGain(std::optional<float> gain)
{
	assert(!gain || *gain > 0);
	_fixedGain = gain;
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
	float wantedGain = 0;
	if (_fixedGain)
	{
		// So that the automatic gain begins where the fixed one is
		_level = kTarget / *_fixedGain;
		_holdingPieces = 0;
		wantedGain = *_fixedGain;
	}
	else
	{
		FollowLevel();
		// The piece before this one comes out next. Where the two meet, the gain has to be low enough for both.
		wantedGain = kTarget / std::max(lastLevel, _level);
	}
	_loudest = 0;
	_position %= _delayed.size();
	_gainStep = (wantedGain - _gain) / static_cast<float>(kPieceSamples);
}

void AutomaticGain::FollowLevel()
{
	if (_loudest >= _level)
	{
		_level = _loudest;
		_holdingPieces = _hangPieces;
	}
	else if (_holdingPieces > 0)
		--_holdingPieces;
	else
		_level = std::max(_level * _decay, _loudest);
	_level = std::max(_level, _lowestLevel);
}

void AutomaticGain::Reset()
{
	_delayed = {};
	_position = 0;
	_loudest = 0;
	_level = 0;
	_holdingPieces = 0;
}

} // namespace dsp
