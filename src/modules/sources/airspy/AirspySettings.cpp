// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/airspy/AirspySettings.hpp"

#include "modules/SourcePipeline.hpp"
#include "modules/sources/sdr/NearestValue.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace modules
{

using AirspyPreset = std::array<AirspyGains, kAirspyMaxGainLevel + 1>;

// From the lowest level to the highest one, the same as those of libairspy
constexpr AirspyPreset kSensitivePreset = {{
	{0, 0, 4}, {1, 0, 4}, {2, 0, 4}, {3, 0, 4}, {5, 1, 4}, {6, 2, 4}, {7, 2, 4}, {8, 3, 4}, {9, 4, 4}, {9, 4, 5},
	{12, 4, 5}, {12, 7, 5}, {13, 8, 5}, {14, 9, 5}, {14, 9, 6}, {14, 10, 7}, {14, 10, 8}, {14, 11, 9}, {14, 12, 10},
	{14, 12, 11}, {14, 12, 12}, {14, 12, 13}}};
constexpr AirspyPreset kLinearPreset = {{
	{0, 0, 4}, {0, 0, 5}, {0, 1, 6}, {0, 1, 7}, {0, 1, 8}, {0, 1, 9}, {0, 2, 10}, {1, 2, 10}, {3, 0, 10}, {5, 0, 10},
	{6, 1, 10}, {8, 0, 10}, {9, 0, 10}, {8, 5, 10}, {9, 6, 10}, {9, 6, 11}, {10, 7, 11}, {12, 8, 11}, {13, 9, 11},
	{14, 11, 11}, {14, 12, 12}, {14, 12, 13}}};

// How far each step of the tuner's filter reaches until it has halved the power, in Hz. Measured on one Airspy R2.
constexpr std::array<double, 64> kAirspyFilterSteps = {
	2.07e6, 2.10e6, 2.14e6, 2.18e6, 2.21e6, 2.25e6, 2.29e6, 2.34e6, 2.37e6, 2.42e6, 2.46e6, 2.51e6, 2.56e6, 2.62e6,
	2.66e6, 2.72e6, 2.78e6, 2.84e6, 2.90e6, 2.96e6, 3.03e6, 3.10e6, 3.18e6, 3.26e6, 3.34e6, 3.42e6, 3.52e6, 3.62e6,
	3.72e6, 3.83e6, 3.95e6, 4.07e6, 5.77e6, 5.87e6, 5.97e6, 6.07e6, 6.16e6, 6.27e6, 6.38e6, 6.49e6, 6.62e6, 6.73e6,
	6.85e6, 6.99e6, 7.11e6, 7.26e6, 7.40e6, 7.55e6, 7.69e6, 7.86e6, 8.03e6, 8.21e6, 8.39e6, 8.59e6, 8.78e6, 9.00e6,
	9.23e6, 9.45e6, 9.71e6, 9.95e6, 10.24e6, 10.52e6, 10.82e6, 11.13e6};

// The steps as they are offered: with one decimal in MHz, and only one of those that would then read the same
constexpr std::array<double, 52> kAirspyFilterWidths = {
	2.1e6, 2.2e6, 2.3e6, 2.4e6, 2.5e6, 2.6e6, 2.7e6, 2.8e6, 2.9e6, 3.0e6, 3.1e6, 3.2e6, 3.3e6, 3.4e6, 3.5e6, 3.6e6,
	3.7e6, 3.8e6, 4.0e6, 4.1e6, 5.8e6, 5.9e6, 6.0e6, 6.1e6, 6.2e6, 6.3e6, 6.4e6, 6.5e6, 6.6e6, 6.7e6, 6.8e6, 7.0e6,
	7.1e6, 7.3e6, 7.4e6, 7.5e6, 7.7e6, 7.9e6, 8.0e6, 8.2e6, 8.4e6, 8.6e6, 8.8e6, 9.0e6, 9.2e6, 9.4e6, 9.7e6, 9.9e6,
	10.2e6, 10.5e6, 10.8e6, 11.1e6};

// How much further the automatic filter reaches than what the decimation keeps
constexpr double kAirspyFilterMargin = 100e3;
// What the decimation keeps ends this far below the upper edge of the span. Signals above the edge appear below it as
// images, which are weak enough from 0.7 MHz on. With 1 MHz, some spans would need a filter that the tuner lacks.
constexpr double kAirspyUpperGap = 900e3;

constexpr std::string_view kAirspyCandidate = "1.0.0-rc";

// 10 for "1.0.0-rc10-6"
static int AirspyCandidateNumber(std::string_view firmware)
{
	int number = 0;
	std::from_chars(firmware.data() + kAirspyCandidate.size(), firmware.data() + firmware.size(), number);
	return number;
}

std::string_view NameOf(AirspyGainMode mode)
{
	switch (mode)
	{
	case AirspyGainMode::Sensitive: return "Sensitive";
	case AirspyGainMode::Linear: return "Linear";
	case AirspyGainMode::Manual: return "Manual";
	}
	return "";
}

AirspyGains AirspyGainsOf(const AirspySettings& settings)
{
	const size_t level = static_cast<size_t>(std::clamp(settings.gainLevel, 0, kAirspyMaxGainLevel));
	switch (settings.gainMode)
	{
	case AirspyGainMode::Sensitive: return kSensitivePreset[level];
	case AirspyGainMode::Linear: return kLinearPreset[level];
	case AirspyGainMode::Manual: break;
	}
	return settings.manualGains;
}

void SetAirspyGainMode(AirspySettings& settings, AirspyGainMode mode)
{
	if (mode == AirspyGainMode::Manual && settings.gainMode != AirspyGainMode::Manual)
	{
		settings.manualGains = AirspyGainsOf(settings);
		settings.isLnaAutomatic = false;
		settings.isMixerAutomatic = false;
	}
	settings.gainMode = mode;
}

bool AirspyFirmwareHasRate(std::string_view firmware, double sampleRate)
{
	if (IsListedAirspyRate(sampleRate))
		return true;
	if (!firmware.starts_with(kAirspyCandidate))
		return !firmware.starts_with("0.");
	return AirspyCandidateNumber(firmware) >= AirspyCandidateNumber(kAirspyFirmwareWithAllRates);
}

double AirspyKeptCenter(const AirspySettings& settings)
{
	// Without decimation, and where the gap doesn't fit, the kept part stays in the middle
	const double halfSpan = settings.sampleRate / 2;
	return std::max(0.0, halfSpan - kAirspyUpperGap - halfSpan / settings.decimation);
}

std::span<const double> AirspyFilterWidths(const AirspySettings& settings)
{
	// A narrower one would cut off the centre, and a wider one lets in even more that doesn't belong into the span
	const double center = settings.sampleRate / 2 - AirspyKeptCenter(settings);
	const auto first = std::ranges::lower_bound(kAirspyFilterWidths, center);
	return {first, std::ranges::upper_bound(kAirspyFilterWidths, settings.sampleRate)};
}

// Without decimation. A narrower filter weakens more of the lower end of the span, and a wider one lets in more of what
// lies below it, which appears there as an image.
static double AirspyAutomaticFilterWidth(double sampleRate)
{
	if (sampleRate == 12e6)
		return 11.1e6;
	if (sampleRate == 10e6)
		return 9.4e6;
	return sampleRate == 6e6 ? 5.8e6 : 2.3e6;
}

double AirspyFilterWidth(const AirspySettings& settings)
{
	const std::span<const double> widths = AirspyFilterWidths(settings);
	if (settings.filterWidth > 0)
		return NearestValue(widths, settings.filterWidth);
	const double automatic = AirspyAutomaticFilterWidth(settings.sampleRate);
	// Strong signals below what the decimation keeps don't have to reach the converter
	const double halfSpan = settings.sampleRate / 2;
	const double needed =
		halfSpan - AirspyKeptCenter(settings) + halfSpan / settings.decimation + kAirspyFilterMargin;
	const auto enough = std::ranges::find_if(widths, [needed](double width)
	{
		return kAirspyFilterSteps[static_cast<size_t>(AirspyFilterStep(width))] >= needed;
	});
	return enough == widths.end() ? automatic : std::min(*enough, automatic);
}

int AirspyFilterStep(double width)
{
	const auto nearest =
		std::ranges::min_element(kAirspyFilterSteps, {}, [width](double step) { return std::abs(step - width); });
	return static_cast<int>(nearest - kAirspyFilterSteps.begin());
}

AirspySettings LimitAirspySettings(AirspySettings settings)
{
	settings.gainLevel = std::clamp(settings.gainLevel, 0, kAirspyMaxGainLevel);
	AirspyGains& gains = settings.manualGains;
	gains.lna = std::clamp(gains.lna, 0, kAirspyMaxGains.lna);
	gains.mixer = std::clamp(gains.mixer, 0, kAirspyMaxGains.mixer);
	gains.vga = std::clamp(gains.vga, 0, kAirspyMaxGains.vga);
	settings.sampleRate = NearestValue(kAirspySampleRates, settings.sampleRate);
	settings.filterWidth = settings.filterWidth > 0 ? NearestValue(kAirspyFilterWidths, settings.filterWidth) : 0;
	settings.decimation = LimitDecimation(settings.decimation, kAirspyMaxDecimation);
	settings.ppm = std::clamp(settings.ppm, -kAirspyMaxPpm, kAirspyMaxPpm);
	return settings;
}

} // namespace modules
