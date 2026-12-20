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
	// The highest value that the converter has, where 1 is its full scale
	explicit AdcMeter(float highestValue);

	void Render(const dsp::SignalLevel& level);

private:
	float ToPosition(float amplitude) const;

	const float _highestValue;
	bevel::LevelMeter _meter;
};

} // namespace modules
