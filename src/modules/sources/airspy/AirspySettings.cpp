// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/airspy/AirspySettings.hpp"

#include "modules/SourcePipeline.hpp"
#include "modules/sources/sdr/NearestSampleRate.hpp"

#include <algorithm>
#include <charconv>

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

AirspySettings LimitAirspySettings(AirspySettings settings)
{
	settings.gainLevel = std::clamp(settings.gainLevel, 0, kAirspyMaxGainLevel);
	AirspyGains& gains = settings.manualGains;
	gains.lna = std::clamp(gains.lna, 0, kAirspyMaxGains.lna);
	gains.mixer = std::clamp(gains.mixer, 0, kAirspyMaxGains.mixer);
	gains.vga = std::clamp(gains.vga, 0, kAirspyMaxGains.vga);
	settings.sampleRate = NearestSampleRate(kAirspySampleRates, settings.sampleRate);
	settings.decimation = LimitDecimation(settings.decimation, kAirspyMaxDecimation);
	settings.ppm = std::clamp(settings.ppm, -kAirspyMaxPpm, kAirspyMaxPpm);
	return settings;
}

} // namespace modules
