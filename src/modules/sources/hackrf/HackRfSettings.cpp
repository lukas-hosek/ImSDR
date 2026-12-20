// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfSettings.hpp"

#include "modules/SourcePipeline.hpp"
#include "modules/sources/sdr/NearestSampleRate.hpp"

#include <algorithm>

namespace modules
{

constexpr double kAutomaticFilterShare = 0.75; // of the sample rate

static int LimitGain(int gain, int highest, int step)
{
	return std::clamp(gain, 0, highest) / step * step;
}

double HackRfFilterWidth(const HackRfSettings& settings)
{
	const double wanted = settings.filterWidth > 0 ? settings.filterWidth : settings.sampleRate * kAutomaticFilterShare;
	const auto wider = std::ranges::upper_bound(kHackRfFilterWidths, wanted);
	return wider == kHackRfFilterWidths.begin() ? *wider : *std::prev(wider);
}

HackRfSettings LimitHackRfSettings(HackRfSettings settings)
{
	settings.lnaGain = LimitGain(settings.lnaGain, kHackRfMaxLnaGain, kHackRfLnaGainStep);
	settings.vgaGain = LimitGain(settings.vgaGain, kHackRfMaxVgaGain, kHackRfVgaGainStep);
	settings.sampleRate = NearestSampleRate(kHackRfSampleRates, settings.sampleRate);
	settings.filterWidth = settings.filterWidth > 0 ? HackRfFilterWidth(settings) : 0;
	settings.decimation = LimitDecimation(settings.decimation, kHackRfMaxDecimation);
	settings.ppm = std::clamp(settings.ppm, -kHackRfMaxPpm, kHackRfMaxPpm);
	return settings;
}

} // namespace modules
