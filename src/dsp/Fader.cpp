// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Fader.hpp"

#include <algorithm>

namespace dsp
{

constexpr double kFadeTime = 0.005; // seconds

Fader::Fader(double sampleRate) : _step(static_cast<float>(1 / (kFadeTime * sampleRate))) {}

void Fader::Process(std::span<std::complex<float>> audio, bool isOn)
{
	const float target = isOn ? 1.0f : 0.0f;
	for (size_t i = 0; i < audio.size(); ++i)
	{
		if (_gain == target)
		{
			if (!isOn)
				std::ranges::fill(audio.subspan(i), 0.0f);
			return;
		}
		_gain = std::clamp(_gain + (isOn ? _step : -_step), 0.0f, 1.0f);
		audio[i] *= _gain;
	}
}

} // namespace dsp
