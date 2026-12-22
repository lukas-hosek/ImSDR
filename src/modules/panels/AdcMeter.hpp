// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/SignalLevel.hpp"

#include <imgui_bevel/LevelMeter.hpp>

namespace modules
{

// The row of an SDR's panel that shows how much of its analog-to-digital converter the signal fills
class AdcMeter final
{
public:
	// highestValue is where the signal clips, and 1 is the converter's full scale. The last part of the meter, headroom
	// in dB, is marked as too much for a signal that may still get stronger.
	AdcMeter(float highestValue, float headroom);

	void Render(const dsp::SignalLevel& level);

private:
	float ToPosition(float amplitude) const;

	const float _highestValue;
	bevel::LevelMeter _meter;
};

} // namespace modules
