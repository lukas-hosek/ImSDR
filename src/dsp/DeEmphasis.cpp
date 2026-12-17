// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/DeEmphasis.hpp"

#include <cmath>
#include <numbers>

namespace dsp
{

// The digital filter is as strong as the analog one at 0 Hz and at this frequency. From one to the other it is off by
// less than 0.1 dB.
constexpr double kMatchedFrequency = 15'000;

void DeEmphasis::SetTimeConstant(double seconds)
{
	if (seconds == _timeConstant)
		return;
	_timeConstant = seconds;
	if (seconds == 0)
	{
		_inputGain = 1;
		_lastInputGain = 0;
		_lastOutputGain = 0;
		return;
	}
	// The same decay as the analog network. That alone would let too much of the highest tones through, so a second
	// coefficient is calculated from the quadratic equation for the gain at the matched frequency.
	const double decay = std::exp(-1 / (seconds * _sampleRate));
	const double angle = 2 * std::numbers::pi * kMatchedFrequency / _sampleRate;
	const double analogGain = 1 / std::hypot(1, 2 * std::numbers::pi * kMatchedFrequency * seconds);
	const double decayGain = (1 - decay) / std::abs(1.0 - std::polar(decay, -angle));
	const double ratio = std::pow(analogGain / decayGain, 2);
	const double half = (ratio - std::cos(angle)) / (1 - ratio);
	const double zero = half - std::sqrt(half * half - 1);
	_inputGain = static_cast<float>((1 - decay) / (1 + zero));
	_lastInputGain = static_cast<float>(zero) * _inputGain;
	_lastOutputGain = static_cast<float>(decay);
}

void DeEmphasis::Process(std::span<std::complex<float>> audio)
{
	for (std::complex<float>& sample : audio)
	{
		const std::complex<float> output =
			_inputGain * sample + _lastInputGain * _lastInput + _lastOutputGain * _lastOutput;
		_lastInput = sample;
		_lastOutput = output;
		sample = output;
	}
}

} // namespace dsp
