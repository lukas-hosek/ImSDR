// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioSettings.hpp"

#include <algorithm>
#include <cmath>
#include <span>

namespace modules
{

static double FindNearest(std::span<const double> values, double wanted)
{
	return *std::ranges::min_element(values, {}, [wanted](double value) { return std::abs(value - wanted); });
}

RadioSettings LimitRadioSettings(RadioSettings settings)
{
	settings.wfm.filterWidth = FindNearest(kWfmFilterWidths, settings.wfm.filterWidth);
	settings.wfm.deEmphasis = FindNearest(kWfmDeEmphases, settings.wfm.deEmphasis);
	settings.volume = std::clamp(settings.volume, 0.0f, 1.0f);
	return settings;
}

} // namespace modules
