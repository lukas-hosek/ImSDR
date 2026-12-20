// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/AdcMeter.hpp"

#include "modules/panels/IModulePanel.hpp"
#include "modules/panels/LevelScale.hpp"

#include <cmath>
#include <imgui_bevel/Form.hpp>

namespace modules
{

// The meter shows this many dB below the converter's highest value. The last ones are too much for a signal that may
// still get stronger.
constexpr float kAdcMeterRange = 50.0f;
constexpr float kAdcHeadroom = 6.0f;

AdcMeter::AdcMeter(float highestValue) : _highestValue(highestValue), _meter(kAdcHeadroom / kAdcMeterRange)
{
}

float AdcMeter::ToPosition(float amplitude) const
{
	return ToMeter(amplitude / _highestValue, kAdcMeterRange);
}

void AdcMeter::Render(const dsp::SignalLevel& level)
{
	bevel::Form::Row("ADC", kPanelControlColumn);
	_meter.Render(ToPosition(std::sqrt(level.power)), ToPosition(level.peak));
}

} // namespace modules
