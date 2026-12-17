// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <string>

namespace modules
{

struct WfmSettings
{
	double filterWidth = 200'000; // Hz
	double deEmphasis = 50;       // µs, 0 = off

	bool operator==(const WfmSettings&) const = default;
};

struct RadioSettings
{
	int version = 1;
	WfmSettings wfm;

	// Left alone by bookmarks
	std::string label;   // empty: "Radio" and its number
	float volume = 0.7f; // 0 to 1, 0 = muted

	bool operator==(const RadioSettings&) const = default;
};

constexpr std::array<double, 3> kWfmFilterWidths = {150'000, 200'000, 250'000};
constexpr std::array<double, 3> kWfmDeEmphases = {50, 75, 0};

// With every value at one of those that the radio has
RadioSettings LimitRadioSettings(RadioSettings settings);

// What the volume does to the audio. Squared, because the ear hears half the amplitude as only a little quieter.
inline float RadioGain(const RadioSettings& settings) { return settings.volume * settings.volume; }

} // namespace modules
