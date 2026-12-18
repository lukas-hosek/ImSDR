// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockPool.hpp"
#include "dsp/ToneSquelch.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/TestStation.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <thread>

using modules::RadioControl;
using modules::RadioMode;
using modules::RadioModule;
using modules::RadioProcessor;
using modules::RadioSettings;
using modules::StateUse;

using Station = test::TestStation;
constexpr double kStationRate = Station::kSampleRate;
constexpr int kStationBlockSamples = Station::kBlockSamples;
constexpr int kAudioPerBlock = 480;
constexpr double kStationFrequency = Station::kFrequency;
constexpr double kStationTone = Station::kTone;

// The amplitude of the station's tone in one channel
static double MeasureTone(std::span<const audio::StereoSample> audio,
	float audio::StereoSample::* channel = &audio::StereoSample::left)
{
	std::complex<double> sum;
	for (size_t i = 0; i < audio.size(); ++i)
	{
		const double angle = 2 * std::numbers::pi * kStationTone * static_cast<double>(i) / audio::kSampleRate;
		sum += static_cast<double>(audio[i].*channel) * std::polar(1.0, -angle);
	}
	return 2 * std::abs(sum) / static_cast<double>(audio.size());
}

// The processing half of a radio without its thread
struct ProcessorTester
{
	explicit ProcessorTester(Station& station) : station(station)
	{
		control.frequency = kStationFrequency;
		processor.SetControl(control);
		processor.ApplySettings();
		processor.StreamStarted(station.Info());
	}

	// Receives for a while and returns the last blocks of what is heard
	std::vector<audio::StereoSample> Listen(int blockCount = 60)
	{
		std::vector<audio::StereoSample> heard;
		for (int i = 0; i < blockCount; ++i)
		{
			processor.ApplySettings();
			processor.Process(*station.NextBlock());
			const std::span<const audio::StereoSample> audio = app.audioOut.Play(kAudioPerBlock);
			if (i >= blockCount - 10)
				heard.insert(heard.end(), audio.begin(), audio.end());
		}
		return heard;
	}

	Station& station;
	test::TestContext app;
	RadioControl control;
	RadioProcessor processor{app.mixer.AddInput()};
};

// How loud the station's tone is at this volume, after the de-emphasis
static double ExpectedLevel(double volume)
{
	return volume * volume / std::hypot(1, 2 * std::numbers::pi * kStationTone * 50e-6);
}

TEST(RadioPlaysTheStation)
{
	Station station;
	ProcessorTester tester(station);
	CHECK_NEAR(MeasureTone(tester.Listen()), ExpectedLevel(0.7), 0.01);
	// The beginning is a little louder
	tester.processor.TakeAudioLevel();
	tester.Listen(1);
	const dsp::SignalLevel level = tester.processor.TakeAudioLevel();
	CHECK_NEAR(level.peak, ExpectedLevel(1), 0.01);
	CHECK_NEAR(std::sqrt(2 * level.power), ExpectedLevel(1), 0.01);
	CHECK_EQUAL(tester.processor.SpanWidth(), kStationRate);

	tester.control.settings.volume = 1;
	tester.processor.SetControl(tester.control);
	CHECK_NEAR(MeasureTone(tester.Listen()), ExpectedLevel(1), 0.01);
	tester.control.settings.volume = 0;
	tester.processor.SetControl(tester.control);
	CHECK_EQUAL(MeasureTone(tester.Listen()), 0.0);

	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	CHECK_EQUAL(tester.processor.TakeAudioLevel().power, 0.0f);
	CHECK_EQUAL(tester.processor.SpanWidth(), 0.0);
}

TEST(RadioSettingsChangeWhileItReceives)
{
	Station station;
	ProcessorTester tester(station);
	tester.control.settings.volume = 1;
	tester.processor.SetControl(tester.control);
	CHECK_NEAR(MeasureTone(tester.Listen()), ExpectedLevel(1), 0.002);
	tester.control.settings.wfm.deEmphasis = 0;
	tester.processor.SetControl(tester.control);
	CHECK_NEAR(MeasureTone(tester.Listen()), 1, 0.002);
}

TEST(RadioIsSilentBesideTheSpan)
{
	Station station;
	ProcessorTester tester(station);
	for (const double frequency : {98.91e6, 98.09e6, 433e6})
	{
		tester.control.frequency = frequency;
		tester.processor.SetControl(tester.control);
		CHECK_EQUAL(MeasureTone(tester.Listen()), 0.0);
	}
	tester.control.frequency = kStationFrequency;
	tester.processor.SetControl(tester.control);
	CHECK_NEAR(MeasureTone(tester.Listen()), ExpectedLevel(0.7), 0.01);
}

// Blocks that wait in the queue still have the converter that was used when they were received
TEST(RadioStaysOnItsStationWhileTheConverterChanges)
{
	using Mixing = dsp::Converter::Mixing;
	for (const dsp::Converter& converter :
		{dsp::Converter{Mixing::SdrPlusLo, 9750e6}, dsp::Converter{Mixing::SdrMinusLo, 50e6}})
	{
		Station station;
		ProcessorTester tester(station);
		tester.control.frequency = converter.ToRf(kStationFrequency);
		tester.control.converter = converter;
		tester.processor.SetControl(tester.control);
		CHECK_NEAR(MeasureTone(tester.Listen()), ExpectedLevel(0.7), 0.01);
	}
}

// The broadcast has its tone on the left only, at 0.8 of the full deviation. With all of the deviation used, the
// narrower filters cut enough of the signal to let some of the tone over to the right.
TEST(RadioFindsTheStationsNameAndStereo)
{
	Station station(98.5e6, Station::Program::Broadcast);
	ProcessorTester tester(station);
	modules::SetFilterWidth(tester.control.settings, 250'000);
	tester.processor.SetControl(tester.control);
	std::vector<audio::StereoSample> heard = tester.Listen(250);
	modules::RadioStatus status = tester.processor.LatestStatus();
	CHECK(status.isStereo);
	CHECK(status.rds.hasStationName);
	CHECK_EQUAL(status.rds.programId, Station::kProgramId);
	CHECK_EQUAL(dsp::RdsToUtf8(status.rds.stationName), Station::kStationName);
	CHECK(status.rds.hasRadioText);
	CHECK_EQUAL(dsp::RdsToUtf8(std::span(status.rds.radioText).first(status.rds.radioTextLength)), Station::kRadioText);
	CHECK_NEAR(MeasureTone(heard), 0.8 * ExpectedLevel(0.7), 0.01);
	CHECK(MeasureTone(heard, &audio::StereoSample::right) < 0.001);

	// Another frequency may be another station. Stereo follows the pilot tone.
	tester.control.frequency = kStationFrequency + 1'000;
	tester.processor.SetControl(tester.control);
	tester.Listen(1);
	status = tester.processor.LatestStatus();
	CHECK(!status.rds.hasStationName);
	CHECK_EQUAL(status.rds.programId, 0);
	CHECK(status.isStereo);
	tester.control.frequency = kStationFrequency;
	tester.processor.SetControl(tester.control);
	tester.Listen(250);
	CHECK(tester.processor.LatestStatus().rds.hasStationName);

	// Other modes have neither
	tester.control.settings.mode = RadioMode::Nfm;
	tester.processor.SetControl(tester.control);
	tester.Listen(250);
	status = tester.processor.LatestStatus();
	CHECK(!status.isStereo);
	CHECK(!status.rds.hasStationName);
	tester.control.settings.mode = RadioMode::Wfm;
	tester.processor.SetControl(tester.control);
	tester.Listen(250);
	CHECK(tester.processor.LatestStatus().rds.hasStationName);

	// Both can be turned off, and the station then sounds in mono
	tester.control.settings.wfm.stereo = false;
	tester.control.settings.wfm.rds = false;
	tester.processor.SetControl(tester.control);
	heard = tester.Listen(250);
	status = tester.processor.LatestStatus();
	CHECK(!status.isStereo);
	CHECK(!status.rds.hasStationName);
	CHECK_NEAR(MeasureTone(heard), 0.4 * ExpectedLevel(0.7), 0.01);
	CHECK_NEAR(MeasureTone(heard, &audio::StereoSample::right), 0.4 * ExpectedLevel(0.7), 0.01);
	tester.control.settings.wfm.stereo = true;
	tester.control.settings.wfm.rds = true;
	tester.processor.SetControl(tester.control);
	tester.Listen(250);
	status = tester.processor.LatestStatus();
	CHECK(status.isStereo);
	CHECK(status.rds.hasStationName);

	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	status = tester.processor.LatestStatus();
	CHECK(!status.isStereo);
	CHECK(!status.rds.hasStationName);
}

TEST(RadioAllocatesNothingWhileItReceives)
{
	Station station(98.5e6, Station::Program::Broadcast);
	ProcessorTester tester(station);
	uint64_t allocations = 0;
	for (int i = 0; i < 100; ++i)
	{
		RadioSettings& settings = tester.control.settings;
		// Every mode with every filter, the squelch and the AGC on and off
		settings.mode = modules::kRadioModes[static_cast<size_t>(i / 4 % modules::kRadioModes.size())];
		const std::span<const double> widths = modules::FilterWidths(settings.mode);
		modules::SetFilterWidth(settings, widths[static_cast<size_t>(i) % widths.size()]);
		modules::CurrentModeSettings(settings).squelch = i % 2 == 0 ? std::optional(-60.0f) : std::nullopt;
		modules::CurrentModeSettings(settings).agc = static_cast<modules::AgcSpeed>(i % 3);
		settings.wfm.deEmphasis = modules::kWfmDeEmphases[static_cast<size_t>(i / 3 % 3)];
		settings.wfm.stereo = i / 7 % 2 == 0;
		settings.wfm.rds = i / 11 % 2 == 0;
		settings.am.detector = static_cast<modules::AmDetector>(i / 5 % 2);
		const double tone = dsp::kCtcssTones[static_cast<size_t>(i) % dsp::kCtcssTones.size()];
		settings.nfm.toneSquelch = i / 3 % 2 == 0 ? std::optional(tone) : std::nullopt;
		settings.am.noiseBlanker = settings.ssb.noiseBlanker = settings.cw.noiseBlanker = i / 5 % 2 == 0;
		settings.am.autoNotch = settings.ssb.autoNotch = i / 7 % 2 == 0;
		settings.ssb.noiseReduction = static_cast<modules::NoiseReduction>(i % 3);
		settings.cw.peakFilter = i / 11 % 2 == 0;
		settings.volume = static_cast<float>(i) / 100;
		settings.label = std::string(static_cast<size_t>(i), 'x');
		tester.control.frequency = kStationFrequency + 1000 * i;
		tester.processor.SetControl(tester.control);
		const base::Ref<dsp::Block> block = station.NextBlock();

		const uint64_t before = test::AllocationCount();
		tester.processor.ApplySettings();
		tester.processor.Process(*block);
		allocations += test::AllocationCount() - before;
		tester.app.audioOut.Play(kAudioPerBlock);
	}
	// Long enough for stereo and the station's name
	tester.control = {.frequency = kStationFrequency};
	tester.processor.SetControl(tester.control);
	for (int i = 0; i < 250; ++i)
	{
		const base::Ref<dsp::Block> block = station.NextBlock();
		const uint64_t before = test::AllocationCount();
		tester.processor.ApplySettings();
		tester.processor.Process(*block);
		tester.processor.LatestStatus();
		allocations += test::AllocationCount() - before;
		tester.app.audioOut.Play(kAudioPerBlock);
	}
	CHECK(tester.processor.LatestStatus().rds.hasStationName);
	CHECK_EQUAL(allocations, 0u);
	// The counter works
	const uint64_t before = test::AllocationCount();
	const base::AlignedBuffer<float> buffer(100);
	const std::vector<int> numbers(100);
	CHECK_EQUAL(test::AllocationCount() - before, 2u);
}

TEST(RadioModuleReceivesOnItsOwnThread)
{
	Station station;
	test::TestContext app;
	RadioModule radio(app.context, 2);
	CHECK_EQUAL(radio.Label(), "Radio 2");
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	station.Begin();
	std::vector<audio::StereoSample> heard;
	for (int i = 0; i < 60; ++i)
	{
		station.stream.Publish(station.NextBlock());
		while (radio.Health().fill > 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		radio.Update();
		const std::span<const audio::StereoSample> audio = app.audioOut.Play(kAudioPerBlock);
		if (i >= 50)
			heard.insert(heard.end(), audio.begin(), audio.end());
	}
	CHECK_NEAR(MeasureTone(heard), ExpectedLevel(0.7), 0.05);
	CHECK(radio.AudioLevel().power > 0.1f);
	CHECK(!radio.IsSpanTooNarrow());
	CHECK_EQUAL(radio.Health().gaps, 0u);

	// The audio fades out
	radio.Close();
	while (!radio.IsClosed())
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	const std::span<const audio::StereoSample> end = app.audioOut.Play(kAudioPerBlock);
	CHECK(std::abs(end.back().left) == 0);
	station.End();
}

TEST(RadioModuleNamesTheStation)
{
	Station station(98.5e6, Station::Program::Broadcast);
	test::TestContext app;
	RadioModule radio(app.context, 1);
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	CHECK_EQUAL(radio.ProposeBookmarkName(), "98.7 MHz WFM");
	station.Begin();
	for (int i = 0; i < 250; ++i)
	{
		station.stream.Publish(station.NextBlock());
		while (radio.Health().fill > 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		app.audioOut.Play(kAudioPerBlock);
	}
	radio.Update();
	CHECK(radio.Status().isStereo);
	CHECK_EQUAL(radio.StationName(), "TEST FM");
	CHECK_EQUAL(radio.RadioText(), Station::kRadioText);
	CHECK_EQUAL(radio.ProposeBookmarkName(), "TEST FM");
	station.End();
	for (int i = 0; i < 2000 && radio.Status().rds.hasStationName; ++i)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		radio.Update();
	}
	CHECK_EQUAL(radio.StationName(), "");
	CHECK_EQUAL(radio.RadioText(), "");
	CHECK_EQUAL(radio.ProposeBookmarkName(), "98.7 MHz WFM");
}

// The same frequency means another one at the tuner
TEST(RadioTakesAnotherConverterWithoutAnotherFrequency)
{
	Station station;
	test::TestContext app;
	RadioModule radio(app.context, 1);
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	radio.SetCenter(kStationFrequency, {dsp::Converter::Mixing::SdrMinusLo, 50e6});
	station.Begin();
	for (int i = 0; i < 20; ++i)
	{
		station.stream.Publish(station.NextBlock());
		while (radio.Health().fill > 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	// Before the end, which clears the level
	radio.Update();
	CHECK_EQUAL(radio.AudioLevel().peak, 0.0f);
	station.End();
}

TEST(RadioFadesOutForGoodWhenItIsClosed)
{
	Station station;
	test::TestContext app;
	RadioModule radio(app.context, 1);
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	station.Begin();
	const auto isSilent = [&]
	{
		return std::ranges::all_of(app.audioOut.Play(kAudioPerBlock), [](audio::StereoSample sample)
		{
			return sample.left == 0 && sample.right == 0;
		});
	};
	for (int i = 0; i < 30; ++i)
	{
		station.stream.Publish(station.NextBlock());
		while (radio.Health().fill > 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		isSilent();
	}
	CHECK(!isSilent());
	// Settings that the thread takes up with the blocks still in its queue, after the close
	for (int i = 0; i < 3; ++i)
		station.stream.Publish(station.NextBlock());
	RadioSettings settings = radio.Settings();
	settings.volume = 0.9f;
	radio.SetSettings(settings);
	radio.Close();
	while (!radio.IsClosed())
	{
		radio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	// Faded out
	isSilent();
	CHECK(isSilent());
	CHECK(isSilent());
	station.End();
}

TEST(RadioLeavesTheMixAtOnceWhenItIsDestroyed)
{
	Station station;
	test::TestContext app;
	std::optional<RadioModule> radio(std::in_place, app.context, 1);
	radio->SetInput(&station.stream);
	radio->SetCenter(kStationFrequency, {});
	station.Begin();
	const auto receive = [&]
	{
		station.stream.Publish(station.NextBlock());
		while (radio->Health().fill > 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
	};
	const auto isSilent = [&]
	{
		return std::ranges::all_of(app.audioOut.Play(kAudioPerBlock), [](audio::StereoSample sample)
		{
			return sample.left == 0 && sample.right == 0;
		});
	};
	for (int i = 0; i < 30; ++i)
	{
		receive();
		isSilent();
	}
	CHECK(!isSilent());
	receive();
	receive();
	radio.reset();
	CHECK(isSilent());
	station.End();
}

TEST(RadioSaysThatTheSpanIsTooNarrow)
{
	dsp::BlockPool pool(100 * sizeof(std::complex<float>));
	dsp::BlockStream stream;
	test::TestContext app;
	RadioModule radio(app.context, 1);
	radio.SetInput(&stream);
	CHECK(!radio.IsSpanTooNarrow());
	stream.BeginRun({.sampleRate = 125'000, .maxBlockSamples = 100}, pool);
	const auto waitFor = [&radio](bool expected)
	{
		for (int i = 0; i < 2000 && radio.IsSpanTooNarrow() != expected; ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		return radio.IsSpanTooNarrow() == expected;
	};
	CHECK(waitFor(true));
	stream.EndRun(dsp::RunEnd::Stopped);
	stream.ReleaseRun();
	CHECK(waitFor(false));
}

TEST(RadioHasABand)
{
	test::TestContext app;
	RadioModule radio(app.context, 1);
	CHECK(radio.AsTunable() == &radio);
	radio.SetCenter(96.6e6, {});
	CHECK_EQUAL(radio.GetBand().Lowest(), 96.5e6);
	CHECK_EQUAL(radio.GetBand().Highest(), 96.7e6);
	RadioSettings settings = radio.Settings();
	modules::SetFilterWidth(settings, 250'000);
	radio.SetSettings(settings);
	CHECK_EQUAL(radio.GetBand().Width(), 250'000.0);
	CHECK_EQUAL(radio.GetBand().center, 96.6e6);
	CHECK_EQUAL(radio.ProposeBookmarkName(), "96.6 MHz WFM");
	radio.SetCenter(10'489'550'123.0, {});
	CHECK_EQUAL(radio.ProposeBookmarkName(), "10489.550123 MHz WFM");

	// Each mode has its own filter. LSB has the edges of USB, mirrored.
	settings.mode = modules::RadioMode::Usb;
	radio.SetSettings(settings);
	CHECK_EQUAL(radio.GetBand().lowEdge, 300.0);
	CHECK_EQUAL(radio.GetBand().highEdge, 2'700.0);
	settings.mode = modules::RadioMode::Lsb;
	radio.SetSettings(settings);
	CHECK_EQUAL(radio.GetBand().lowEdge, -2'700.0);
	CHECK_EQUAL(radio.GetBand().highEdge, -300.0);
	CHECK_EQUAL(radio.ProposeBookmarkName(), "10489.550123 MHz LSB");
	settings.mode = modules::RadioMode::Nfm;
	modules::SetFilterWidth(settings, 25'000);
	radio.SetSettings(settings);
	CHECK_EQUAL(radio.GetBand().Width(), 25'000.0);
	settings.mode = modules::RadioMode::Wfm;
	radio.SetSettings(settings);
	CHECK_EQUAL(radio.GetBand().Width(), 250'000.0);
}

TEST(RadioStateIsSavedAndLoaded)
{
	test::TestContext app;
	RadioModule radio(app.context, 1);
	const RadioSettings settings{
		.mode = modules::RadioMode::Cw,
		.wfm = {.common = {.lowEdge = -75'000, .highEdge = 75'000}, .deEmphasis = 75},
		.nfm = {.common = {.lowEdge = -4'000, .highEdge = 4'000, .squelch = -80}, .cutSubAudio = false},
		.am = {.common = {.lowEdge = -3'000, .highEdge = 3'000, .agc = modules::AgcSpeed::Fast},
			.detector = modules::AmDetector::Sync},
		.ssb = {.common = {.lowEdge = 100, .highEdge = 2'900, .agc = modules::AgcSpeed::Off}},
		.cw = {.pitch = 500},
		.label = "Kitchen \"1\"",
		.volume = 0.25f,
	};
	radio.SetSettings(settings);
	CHECK_EQUAL(radio.Label(), "Kitchen \"1\"");
	const std::string state = radio.SaveState();
	// By name, so that the order of the modes may change
	CHECK(state.contains(R"("mode":"Cw")"));

	RadioModule other(app.context, 2);
	CHECK(other.LoadState(state, StateUse::Session).has_value());
	CHECK(other.Settings() == settings);

	// A bookmark changes only what belongs to the signal
	RadioModule third(app.context, 3);
	third.SetSettings({.label = "Third", .volume = 0.5f});
	CHECK(third.LoadState(state, StateUse::Bookmark).has_value());
	CHECK_EQUAL(third.Label(), "Third");
	CHECK_EQUAL(third.Settings().volume, 0.5f);
	CHECK(third.Settings().wfm == settings.wfm);
	CHECK(third.Settings().mode == settings.mode);

	// What is missing gets its default, and what is broken changes nothing
	CHECK(!other.LoadState(R"({"volume":)", StateUse::Session).has_value());
	CHECK(other.Settings() == settings);
	CHECK(other.LoadState(R"({"volume":0.5})", StateUse::Session).has_value());
	CHECK(other.Settings() == RadioSettings{.volume = 0.5f});
}

// USB and LSB share theirs
TEST(RadioResetsOnlyTheCurrentMode)
{
	const auto isSideband = [](RadioMode mode) { return mode == RadioMode::Usb || mode == RadioMode::Lsb; };
	for (const RadioMode mode : modules::kRadioModes)
	{
		RadioSettings settings{.mode = mode, .volume = 0.2f};
		for (const RadioMode other : modules::kRadioModes)
		{
			settings.mode = other;
			modules::CurrentModeSettings(settings).squelch = -50.0f;
		}
		settings.mode = mode;
		modules::ResetCurrentMode(settings);
		CHECK_EQUAL(settings.volume, 0.2f);
		for (const RadioMode other : modules::kRadioModes)
		{
			settings.mode = other;
			const bool isReset = other == mode || (isSideband(other) && isSideband(mode));
			CHECK_EQUAL(modules::CurrentModeSettings(settings).squelch.has_value(), !isReset);
		}
	}
}

TEST(RadioTakesOnlyPossibleSettings)
{
	test::TestContext app;
	RadioModule radio(app.context, 1);
	const auto load = [&radio](const char* json)
	{
		CHECK(radio.LoadState(json, StateUse::Session).has_value());
		return radio.Settings();
	};
	const auto width = [](const modules::ModeSettings& mode) { return mode.highEdge - mode.lowEdge; };

	RadioSettings settings = load(R"({"volume":-3,"wfm":{"common":{"lowEdge":-1e9,"highEdge":1e9},"deEmphasis":60}})");
	CHECK_EQUAL(settings.volume, 0.0f);
	CHECK_EQUAL(width(settings.wfm.common), 250'000.0);
	CHECK_EQUAL(settings.wfm.deEmphasis, 50.0);
	settings = load(R"({"volume":7,"wfm":{"common":{"lowEdge":0,"highEdge":1}},"cw":{"pitch":660}})");
	CHECK_EQUAL(settings.volume, 1.0f);
	CHECK_EQUAL(width(settings.wfm.common), 150'000.0);
	CHECK_EQUAL(settings.cw.pitch, 700.0);

	// The other modes may have any edges that their filters allow. All but SSB are the same on both sides.
	settings = load(
		R"({"nfm":{"common":{"lowEdge":-9e3,"highEdge":1}},"am":{"common":{"lowEdge":-1,"highEdge":3e3}}})");
	CHECK_EQUAL(settings.nfm.common.lowEdge, -1'500.0);
	CHECK_EQUAL(settings.nfm.common.highEdge, 1'500.0);
	CHECK_EQUAL(settings.am.common.lowEdge, -3'000.0);
	settings = load(R"({"ssb":{"common":{"lowEdge":-50,"highEdge":2e4}},"cw":{"common":{"highEdge":1e5}}})");
	CHECK_EQUAL(settings.ssb.common.lowEdge, 0.0);
	CHECK_EQUAL(settings.ssb.common.highEdge, 6'000.0);
	CHECK_EQUAL(settings.cw.common.highEdge, 1'500.0);
	settings = load(R"({"ssb":{"common":{"lowEdge":900,"highEdge":950}}})");
	CHECK_EQUAL(settings.ssb.common.highEdge, 1'100.0);
	settings = load(R"({"ssb":{"common":{"lowEdge":2e3,"highEdge":3e3}}})");
	CHECK_EQUAL(settings.ssb.common.lowEdge, 1'000.0);
	CHECK_EQUAL(settings.ssb.common.highEdge, 3'000.0);

	// The squelch in whole dB
	settings = load(R"({"am":{"common":{"squelch":-500}},"cw":{"common":{"squelch":-60.4}}})");
	CHECK(settings.am.common.squelch == -130.0f);
	CHECK(settings.cw.common.squelch == -60.0f);
	CHECK(!settings.nfm.common.squelch.has_value());
	settings.am.common.squelch = std::numeric_limits<float>::quiet_NaN();
	settings.cw.common.squelch = std::numeric_limits<float>::infinity();
	radio.SetSettings(settings);
	CHECK(!radio.Settings().am.common.squelch.has_value());
	CHECK(!radio.Settings().cw.common.squelch.has_value());
	// A mode that doesn't exist changes nothing
	CHECK(!radio.LoadState(R"({"mode":"Fm"})", StateUse::Session).has_value());

	// A grid from the list, the nearest one
	settings = load(
		R"({"wfm":{"common":{"snapHz":90000}},"nfm":{"common":{"snapHz":0}},"am":{"common":{"snapHz":1e9}}})");
	CHECK_EQUAL(settings.wfm.common.snapHz, 100'000.0);
	CHECK_EQUAL(settings.nfm.common.snapHz, 10.0);
	CHECK_EQUAL(settings.am.common.snapHz, 200'000.0);
}

TEST(RadioEdgesAreDraggedWithinTheirLimits)
{
	test::TestContext app;
	RadioModule radio(app.context, 1);
	radio.SetCenter(14.2e6, {});
	const auto edges = [&radio] { return std::pair(radio.GetBand().lowEdge, radio.GetBand().highEdge); };
	// WFM has a fixed choice of widths
	CHECK(!radio.CanSetEdges());
	radio.SetEdge(modules::BandEdge::High, 50e3);
	CHECK(edges() == std::pair(-100e3, 100e3));

	RadioSettings settings = radio.Settings();
	settings.mode = modules::RadioMode::Usb;
	radio.SetSettings(settings);
	CHECK(radio.CanSetEdges());
	CHECK_EQUAL(radio.ShortLabel(), "USB");
	CHECK_EQUAL(radio.SnapStep(), 10.0);
	radio.SetEdge(modules::BandEdge::High, 2'400.4);
	CHECK(edges() == std::pair(300.0, 2'400.0));
	radio.SetEdge(modules::BandEdge::Low, 500);
	CHECK(edges() == std::pair(500.0, 2'400.0));
	// Not past the other edge, and not below the carrier
	radio.SetEdge(modules::BandEdge::Low, 2'500);
	CHECK(edges() == std::pair(1'000.0, 2'400.0));
	radio.SetEdge(modules::BandEdge::High, 900);
	CHECK(edges() == std::pair(1'000.0, 1'200.0));
	radio.SetEdge(modules::BandEdge::Low, -300);
	CHECK(edges() == std::pair(0.0, 1'200.0));
	radio.SetEdge(modules::BandEdge::High, 900);
	CHECK(edges() == std::pair(0.0, 900.0));
	// The other edge stays where it is
	radio.SetEdge(modules::BandEdge::Low, 800);
	CHECK(edges() == std::pair(700.0, 900.0));
	radio.SetEdge(modules::BandEdge::High, 1e6);
	CHECK(edges() == std::pair(700.0, 6'000.0));

	// LSB mirrors it: its high edge is that of USB's low one
	settings = radio.Settings();
	settings.mode = modules::RadioMode::Lsb;
	radio.SetSettings(settings);
	radio.SetEdge(modules::BandEdge::High, -300);
	CHECK(edges() == std::pair(-6'000.0, -300.0));
	radio.SetEdge(modules::BandEdge::Low, -2'700);
	CHECK(edges() == std::pair(-2'700.0, -300.0));
	CHECK_EQUAL(radio.Settings().ssb.common.lowEdge, 300.0);

	// Either edge sets both of the others, and the narrowest stays
	settings = radio.Settings();
	settings.mode = modules::RadioMode::Nfm;
	radio.SetSettings(settings);
	radio.SetEdge(modules::BandEdge::Low, -4'000);
	CHECK(edges() == std::pair(-4'000.0, 4'000.0));
	radio.SetEdge(modules::BandEdge::High, 100);
	CHECK(edges() == std::pair(-1'500.0, 1'500.0));
	radio.SetEdge(modules::BandEdge::High, std::numeric_limits<double>::quiet_NaN());
	CHECK(edges() == std::pair(-1'500.0, 1'500.0));
	CHECK_EQUAL(radio.GetBand().center, 14.2e6);
}
