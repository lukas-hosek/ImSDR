// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrSettings.hpp"

#include "modules/SourcePipeline.hpp"
#include "modules/sources/sdr/NearestValue.hpp"

#include <algorithm>
#include <cstdlib>

namespace modules
{

uint32_t RtlSdrFilterRequest(double width)
{
	if (width == kRtlSdrFilterWidths.front())
		return 1'700'000;
	return width == kRtlSdrFilterWidths.back() ? 6'000'000 : 2'430'000;
}

static int NearestRtlSdrGain(int wanted)
{
	const int limited = std::clamp(wanted, kRtlSdrGains.front(), kRtlSdrGains.back());
	return *std::ranges::min_element(kRtlSdrGains, {}, [limited](int gain) { return std::abs(gain - limited); });
}

RtlSdrSettings LimitRtlSdrSettings(RtlSdrSettings settings)
{
	settings.gain = NearestRtlSdrGain(settings.gain);
	settings.sampleRate = NearestValue(kRtlSdrSampleRates, settings.sampleRate);
	settings.filterWidth = NearestValue(kRtlSdrFilterWidths, settings.filterWidth);
	settings.decimation = LimitDecimation(settings.decimation, kRtlSdrMaxDecimation);
	settings.ppm = std::clamp(settings.ppm, -kRtlSdrMaxPpm, kRtlSdrMaxPpm);
	return settings;
}

} // namespace modules
