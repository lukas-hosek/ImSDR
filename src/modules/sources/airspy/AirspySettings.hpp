// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <span>
#include <string_view>

namespace modules
{

// Who divides the gain between the tuner's three stages
enum class AirspyGainMode
{
	Sensitive, // a preset for weak signals: as much as possible in front
	Linear, // a preset for strong signals nearby: as much as possible behind the filters
	Manual
};

// Of the tuner's stages, in its own steps, which aren't dB
struct AirspyGains
{
	int lna = 0;
	int mixer = 0;
	int vga = 0;

	bool operator==(const AirspyGains&) const = default;
};

struct AirspySettings
{
	int version = 1;
	AirspyGainMode gainMode = AirspyGainMode::Sensitive;
	int gainLevel = 10; // of both presets
	AirspyGains manualGains = {.lna = 12, .mixer = 4, .vga = 5};
	// Only in the manual mode: the tuner sets this stage by itself
	bool isLnaAutomatic = false;
	bool isMixerAutomatic = false;
	bool biasTee = false; // puts 4.5 V on the antenna port
	bool suppressesSpurs = true; // where CanSuppressAirspySpurs()

	// These interrupt the samples or change what the span contains, so they can't change while the source is locked
	double sampleRate = 10'000'000; // before the decimation
	double filterWidth = 0; // Hz, 0 = automatic. Kept as it is at a rate that doesn't have it.
	int decimation = 1;
	double ppm = 0; // how much too fast the device's clock runs

	bool operator==(const AirspySettings&) const = default;
};

constexpr int kAirspyMaxGainLevel = 21;
constexpr AirspyGains kAirspyMaxGains = {.lna = 14, .mixer = 15, .vga = 15};
constexpr int kAirspyMaxDecimation = 16;
constexpr double kAirspyMaxPpm = 100;

constexpr std::array<double, 4> kAirspySampleRates = {12e6, 10e6, 6e6, 2.5e6};
// The firmware has the others too, but doesn't list them
constexpr bool IsListedAirspyRate(double sampleRate) { return sampleRate == 10e6 || sampleRate == 2.5e6; }
// Whether the lines that the Airspy adds to the spectrum come from a pattern that repeats exactly, so that it can be
// subtracted. At 2.5 MS/s, they are of another kind.
constexpr bool CanSuppressAirspySpurs(double sampleRate) { return sampleRate != 2.5e6; }
// The first release with the rates that it doesn't list
constexpr std::string_view kAirspyFirmwareWithAllRates = "1.0.0-rc7";

std::string_view NameOf(AirspyGainMode mode); // "Sensitive"
// Those that the stages get, also in a preset
AirspyGains AirspyGainsOf(const AirspySettings& settings);
// The manual mode begins with the gains that the preset had
void SetAirspyGainMode(AirspySettings& settings, AirspyGainMode mode);
// False only for a version that is known to be too old
bool AirspyFirmwareHasRate(std::string_view firmware, double sampleRate);

// How far the centre of what the decimation keeps is above that of the span, in Hz. The tuner's filter counts from the
// upper edge of the span, so the nearer to it the kept part is, the narrower the filter can be.
double AirspyKeptCenter(const AirspySettings& settings);
// The widths of the filter that are of use at this rate and decimation, from the narrowest to the widest one. A
// narrower filter weakens the lower end of the span.
std::span<const double> AirspyFilterWidths(const AirspySettings& settings);
// The one that the settings lead to
double AirspyFilterWidth(const AirspySettings& settings);
// The number of the tuner's setting with this width, from 0 for the narrowest one to 63
int AirspyFilterStep(double width);

// With every value at one of those that the hardware has
AirspySettings LimitAirspySettings(AirspySettings settings);

} // namespace modules
