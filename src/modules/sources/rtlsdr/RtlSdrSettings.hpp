// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <cstdint>

namespace modules
{

struct RtlSdrSettings
{
	int version = 1;
	int gain = 207; // of the tuner, in tenths of a dB
	bool biasTee = false; // puts 4.5 V on the antenna port
	bool dcBlock = true;

	// These interrupt the samples or change what the span contains, so they can't change while the source is locked
	double sampleRate = 2'400'000; // before the decimation
	double filterWidth = 2'800'000; // Hz
	int decimation = 1;
	double ppm = 0; // how much too fast the device's clock runs

	bool operator==(const RtlSdrSettings&) const = default;
};

constexpr int kRtlSdrMaxDecimation = 16;
constexpr double kRtlSdrMaxPpm = 100;

// Below, the tuner receives other frequencies than those it is asked for. The antenna is then connected straight to the
// converter, except in devices with an upconverter.
constexpr double kRtlSdrLowestTunerFrequency = 26.5e6;
// Half of the rate at which the converter samples: without the tuner, everything is mirrored there
constexpr double kRtlSdrFoldingFrequency = 14.4e6;

// The chip takes any rate from 0.9 to 3.2 MS/s. But at some that don't divide its clock of 28.8 MHz evenly, signals
// show up more than once, or samples are lost.
constexpr std::array<double, 9> kRtlSdrSampleRates = {
	0.96e6, 1.2e6, 1.44e6, 1.6e6, 1.8e6, 1.92e6, 2.4e6, 2.88e6, 3.2e6};
// The steps of the R820T, in tenths of a dB. The library takes only these.
constexpr std::array<int, 29> kRtlSdrGains = {0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280,
	297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496};
// How much the tuner's filter really lets through. It has nothing narrower, and the next wider one, 6 MHz, only lets in
// more from outside the span.
constexpr std::array<double, 2> kRtlSdrFilterWidths = {2.1e6, 2.8e6};

// What librtlsdr has to be asked for to get a filter of this width: it counts differently
uint32_t RtlSdrFilterRequest(double width);

// With every value at one of those that the hardware has
RtlSdrSettings LimitRtlSdrSettings(RtlSdrSettings settings);

} // namespace modules
