// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptMeter.hpp"
#include "support/Test.hpp"

using modules::MetopAhrptDecoder;
using modules::MetopAhrptFrame;
using modules::MetopAhrptMeter;
using modules::MetopAhrptReadings;

constexpr double kMeteredWindow = 27 * MetopAhrptDecoder::kFrameSamples / MetopAhrptDecoder::kSampleRate; // seconds
constexpr double kMeteredFrameRate = 27 / kMeteredWindow;

// Feeds a meter with windows of 27 frames each
struct MeterTester
{
	void Window(bool hasSignal, float snr, int goodFrames, int failedFrames = 0, uint64_t lostBefore = 0)
	{
		window.hasSignal = hasSignal;
		window.snr = snr;
		window.symbols[0] = {static_cast<int16_t>(windows), 0};
		time += kMeteredWindow;
		++windows;
		meter.AddWindow(window, time);
		for (int i = 0; i < failedFrames; ++i)
			meter.AddFrame({.isGood = false, .corrected = {bitstream::CcsdsFrameDecoder::kFailed, 16, 16, 16},
				.wrongBits = 1000, .receivedBits = 10'000}, 0);
		for (int i = 0; i < goodFrames; ++i)
			meter.AddFrame({.isGood = true, .corrected = corrected, .wrongBits = wrongBits, .receivedBits = 10'000},
				i == 0 ? lostBefore : 0);
	}

	void Seconds(int count, bool hasSignal, float snr, int goodFrames, int failedFrames = 0)
	{
		for (const double end = time + count; time < end;)
			Window(hasSignal, snr, goodFrames, failedFrames);
	}

	MetopAhrptMeter meter;
	MetopAhrptDecoder::Result window;
	std::array<int, 4> corrected{};
	int wrongBits = 0;
	double time = 0;
	int windows = 0;
};

TEST(AhrptMeterAveragesOverAShortTime)
{
	MeterTester tester;
	tester.meter.BeginRun(false);
	CHECK(!tester.meter.Read().hasSignal);
	CHECK_EQUAL(tester.meter.Read().receivedBits, 0);

	tester.corrected = {4, 0, 0, 2};
	tester.wrongBits = 20;
	tester.Seconds(2, true, 8, 27);
	const MetopAhrptReadings& readings = tester.meter.Read();
	CHECK(readings.hasSignal);
	CHECK_NEAR(readings.snr, 8, 1e-5);
	CHECK_NEAR(readings.receivedBits, 10'000 * kMeteredFrameRate, 0.02 * 10'000 * kMeteredFrameRate);
	CHECK_NEAR(static_cast<double>(readings.wrongBits) / readings.receivedBits, 2e-3, 1e-9);
	CHECK_NEAR(readings.correctedBytes, 1.5, 1e-5);

	// Half a second later the SNR is all new, and the errors are half old
	for (int i = 0; i < 8; ++i)
		tester.Window(true, 4, 0, 27);
	tester.meter.Read();
	CHECK_NEAR(readings.snr, 4, 1e-5);
	CHECK_NEAR(static_cast<double>(readings.wrongBits) / readings.receivedBits, (2e-3 + 0.1) / 2, 1e-6);
	CHECK_NEAR(readings.correctedBytes, (1.5 + 16) / 2, 1e-4);

	// Without markers, there is nothing to average. They may be missing in some of the windows.
	tester.Window(false, 0, 0);
	tester.meter.Read();
	CHECK(readings.hasSignal);
	CHECK_NEAR(readings.snr, 4, 1e-5);
	tester.Seconds(1, false, 0, 0);
	tester.meter.Read();
	CHECK(!readings.hasSignal);
	CHECK_EQUAL(readings.receivedBits, 0);

	tester.Seconds(1, true, 6, 27);
	CHECK(tester.meter.Read().hasSignal);
	tester.meter.EndRun();
	CHECK(!tester.meter.Read().hasSignal);
	CHECK_EQUAL(tester.meter.Read().receivedBits, 0);
}

TEST(AhrptMeterKeepsTheLatestSymbols)
{
	MeterTester tester;
	tester.meter.BeginRun(false);
	for (int i = 0; i < 10; ++i)
		tester.Window(false, 0, 0);
	const MetopAhrptReadings& readings = tester.meter.Read();
	CHECK_EQUAL(readings.batchCount, 10u);
	for (uint32_t number = 6; number < 10; ++number)
		CHECK_EQUAL(readings.symbols[number % MetopAhrptReadings::kBatches][0].real(), static_cast<int>(number));
	tester.meter.BeginRun(true);
	CHECK_EQUAL(tester.meter.Read().batchCount, 0u);
}

TEST(AhrptHistoryBeginsWithTheFirstGoodFrame)
{
	MeterTester tester;
	tester.meter.BeginRun(false);
	const MetopAhrptReadings& readings = tester.meter.Read();
	tester.Seconds(5, false, 0, 0);
	tester.Seconds(5, true, 2, 0, 27);
	CHECK_EQUAL(readings.seconds, 0u);
	tester.Seconds(4, true, 7, 27);
	tester.Seconds(3, true, 4, 14, 13);
	tester.Seconds(2, false, 0, 0);
	CHECK(readings.seconds >= 8 && readings.seconds <= 9);
	const MetopAhrptReadings::Second good = readings.history[1];
	CHECK(good.hasSignal);
	CHECK_NEAR(good.snr, 7, 1e-5);
	CHECK_NEAR(good.received, 1, 0.06);
	CHECK_EQUAL(good.lost, 0.0f);
	const MetopAhrptReadings::Second half = readings.history[5];
	CHECK_NEAR(half.snr, 4, 1e-5);
	CHECK_NEAR(half.received, 0.5, 0.05); // to one window
	CHECK_NEAR(half.lost, 0.5, 0.05);
	// The signal may just have ended, so nothing is lost yet
	const MetopAhrptReadings::Second none = readings.history[readings.seconds - 1];
	CHECK(!none.hasSignal);
	CHECK_EQUAL(none.received + none.lost, 0.0f);
}

TEST(AhrptHistoryShowsADropoutOnceTheSignalIsBack)
{
	MeterTester tester;
	tester.meter.BeginRun(false);
	const MetopAhrptReadings& readings = tester.meter.Read();
	tester.Seconds(3, true, 7, 27);
	const int before = tester.windows;
	tester.Window(true, 3, 0, 27);
	tester.Seconds(4, false, 0, 0);
	const auto lost = static_cast<uint64_t>(27 * (tester.windows - before));
	CHECK(readings.history[4].lost < 0.1f);
	tester.Window(true, 7, 27, 0, lost);
	tester.Seconds(3, true, 7, 27);
	double sum = 0;
	for (const MetopAhrptReadings::Second& second : std::span(readings.history).first(readings.seconds))
	{
		CHECK(second.received + second.lost < 1.06f);
		sum += second.lost * kMeteredFrameRate;
	}
	CHECK_NEAR(sum, static_cast<double>(lost), 1);
	CHECK_NEAR(readings.history[4].lost, 1, 1e-4);
	CHECK_NEAR(readings.history[5].lost, 1, 1e-4);
	CHECK_NEAR(readings.history[0].lost, 0, 0.06);
	CHECK_EQUAL(readings.history[readings.seconds - 1].lost, 0.0f);
}

TEST(AhrptHistoryScrollsAndBeginsAgain)
{
	MeterTester tester;
	tester.meter.BeginRun(false);
	const MetopAhrptReadings& readings = tester.meter.Read();
	tester.Seconds(100, true, 5, 27);
	tester.Seconds(899, true, 9, 27);
	CHECK_EQUAL(readings.seconds, MetopAhrptReadings::kMostSeconds);
	CHECK_NEAR(readings.history[1].snr, 5, 1e-5);
	CHECK_NEAR(readings.history[2].snr, 9, 0.5);
	CHECK_NEAR(readings.history[3].snr, 9, 1e-5);

	// Nothing is left of it a quarter of an hour later
	tester.Seconds(890, false, 0, 0);
	CHECK_EQUAL(readings.seconds, MetopAhrptReadings::kMostSeconds);
	tester.Seconds(20, false, 0, 0);
	CHECK_EQUAL(readings.seconds, 0u);
	tester.Seconds(10, true, 6, 27);
	CHECK(readings.seconds >= 9 && readings.seconds <= 10);
	CHECK_NEAR(readings.history[0].snr, 6, 1e-5);

	// It goes on after a new sample rate, but another run has one of its own, from its first frame on
	tester.meter.EndRun();
	tester.time = 0;
	tester.meter.BeginRun(true);
	tester.Seconds(10, true, 7, 27);
	CHECK(readings.seconds >= 18 && readings.seconds <= 20);
	tester.meter.EndRun();
	const size_t secondsBefore = readings.seconds;
	tester.time = 0;
	tester.meter.BeginRun(false);
	tester.Seconds(5, true, 2, 0, 27);
	CHECK_EQUAL(readings.seconds, secondsBefore);
	tester.Seconds(3, true, 8, 27);
	CHECK(readings.seconds >= 2 && readings.seconds <= 3);
	CHECK_NEAR(readings.history[0].snr, 8, 1e-5);
}
