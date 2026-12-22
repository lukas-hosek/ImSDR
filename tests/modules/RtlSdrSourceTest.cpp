// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrSettings.hpp"
#include "support/Test.hpp"

using modules::RtlSdrSettings;

TEST(RtlSdrSettingsStayWithinTheHardware)
{
	const auto limit = modules::LimitRtlSdrSettings;
	CHECK(limit({}) == RtlSdrSettings());
	CHECK((limit({.gain = 9999, .sampleRate = 1e9, .filterWidth = 6e6, .decimation = 100, .ppm = 1000}) ==
		RtlSdrSettings{.gain = 496, .sampleRate = 3.2e6, .filterWidth = 2.8e6, .decimation = 16, .ppm = 100}));
	CHECK((limit({.gain = -9999, .sampleRate = -1, .filterWidth = 0, .decimation = 0, .ppm = -1000}) ==
		RtlSdrSettings{.gain = 0, .sampleRate = 0.96e6, .filterWidth = 2.1e6, .decimation = 1, .ppm = -100}));
	CHECK((limit({.gain = 200, .sampleRate = 2e6, .filterWidth = 2.3e6, .decimation = 6}) ==
		RtlSdrSettings{.gain = 197, .sampleRate = 1.92e6, .filterWidth = 2.1e6, .decimation = 4}));
	for (const double rate : modules::kRtlSdrSampleRates)
	{
		CHECK_EQUAL(limit({.sampleRate = rate}).sampleRate, rate);
		// Whole fractions of the chip's clock, so that the library gets exactly this rate
		CHECK_EQUAL(28.8e6 / rate, static_cast<double>(static_cast<int>(28.8e6 / rate + 0.5)));
	}
	for (const int gain : modules::kRtlSdrGains)
		CHECK_EQUAL(limit({.gain = gain}).gain, gain);
	for (const double width : modules::kRtlSdrFilterWidths)
		CHECK_EQUAL(limit({.filterWidth = width}).filterWidth, width);
	CHECK_EQUAL(modules::RtlSdrFilterRequest(2.1e6), 1'700'000u);
	CHECK_EQUAL(modules::RtlSdrFilterRequest(2.8e6), 2'430'000u);
}
