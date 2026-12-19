// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IqCorrections.hpp"

#include <array>

namespace modules
{

struct HackRfSettings
{
	int version = 1;
	int lnaGain = 24; // dB
	int vgaGain = 30; // dB
	bool preamp = false;
	bool biasTee = false; // puts 3.3 V on the antenna port
	IqCorrections corrections = {.dcBlock = true};

	// These interrupt the samples, so they can't change while the source is locked
	double sampleRate = 8'000'000; // of the hardware, before the decimation
	double filterWidth = 0; // Hz, 0 = automatic: three quarters of the sample rate
	int decimation = 1;
	double ppm = 0; // how much too fast the device's clock runs

	bool operator==(const HackRfSettings&) const = default;
};

constexpr int kHackRfMaxLnaGain = 40;
constexpr int kHackRfLnaGainStep = 8;
constexpr int kHackRfMaxVgaGain = 62;
constexpr int kHackRfVgaGainStep = 2;
constexpr int kHackRfMaxDecimation = 16;
constexpr double kHackRfMaxPpm = 100;

constexpr std::array<double, 7> kHackRfSampleRates = {2e6, 4e6, 8e6, 10e6, 12.5e6, 16e6, 20e6};
// Of the analog filter in front of the converter
constexpr std::array<double, 16> kHackRfFilterWidths = {
	1.75e6, 2.5e6, 3.5e6, 5e6, 5.5e6, 6e6, 7e6, 8e6, 9e6, 10e6, 12e6, 14e6, 15e6, 20e6, 24e6, 28e6};

// The widest of the filters that isn't wider than wanted, if there is one
double HackRfFilterWidth(const HackRfSettings& settings);
// With every value at one of those that the hardware has
HackRfSettings LimitHackRfSettings(HackRfSettings settings);

} // namespace modules
