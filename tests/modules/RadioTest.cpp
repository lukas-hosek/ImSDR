// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockPool.hpp"
#include "dsp/ToneSquelch.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "support/AllocationCounter.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/MacroPattern.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/TestStation.hpp"
#include "support/UpdateUntil.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

using modules::RadioControl;
using modules::RadioMode;
using modules::RadioModule;
using modules::RadioProcessor;
using modules::RadioSettings;
using RecordingState = modules::RecordingStatus::State;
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

	// Presses or releases REC
	void Record(bool on)
	{
		if (on)
			recording.SetTarget({.format = io::FileFormat::Wav});
		control.recording = {.id = control.recording.id + (on ? 1u : 0u), .on = on};
		processor.SetControl(control);
	}

	Station& station;
	test::TestContext app;
	RadioControl control;
	modules::RecordingWriter recording{"radio disk", test::OpenFakeRecordingFile};
	RadioProcessor processor{app.mixer.AddInput(), recording};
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
		if (modules::AgcSettings* agc = modules::CurrentAgc(settings))
		{
			modules::SetAgcSpeed(settings.mode, *agc, static_cast<modules::AgcSpeed>(i % 3));
			agc->maxGain = i / 3 % 2 == 0 ? 100.0f : 30.0f;
		}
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

	// The audio fades out. Update() goes on while it closes.
	radio.Close();
	while (!radio.IsClosed())
	{
		radio.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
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
		.am = {.common = {.lowEdge = -3'000, .highEdge = 3'000},
			.detector = modules::AmDetector::Envelope,
			.agc = {.decay = 0.2, .maxGain = 60}},
		.ssb = {.common = {.lowEdge = 100, .highEdge = 2'900}, .agc = {.isOn = false, .hang = 0.75, .fixedGain = 55}},
		.cw = {.pitch = 500, .agc = {.hang = 0.4, .decay = 3}},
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
	using modules::RadioMode;
	for (const auto& [mode, name] : {std::pair{RadioMode::Wfm, "wfm"}, {RadioMode::Nfm, "nfm"}, {RadioMode::Am, "am"},
		{RadioMode::Usb, "ssb"}, {RadioMode::Lsb, "ssb"}, {RadioMode::Cw, "cw"}})
	{
		RadioSettings bookmarked = settings;
		bookmarked.mode = mode;
		radio.SetSettings(bookmarked);
		const std::string bookmark = radio.SaveBookmarkState();
		for (const char* const key : {"wfm", "nfm", "am", "ssb", "cw"})
			CHECK_EQUAL(bookmark.contains(std::format("\"{}\":", key)), key == std::string_view(name));
		for (const char* const key : {"label", "volume", "recording", "recordOnlyWhenOpen"})
			CHECK(!bookmark.contains(key));

		RadioSettings expected = {.label = "Third", .volume = 0.5f, .recordingFolder = "/iq"};
		expected.wfm.stereo = false;
		expected.ssb.common.snapHz = 100;
		expected.am.noiseBlanker = true;
		third.SetSettings(expected);
		CHECK(third.LoadState(bookmark, StateUse::Bookmark).has_value());
		expected.mode = mode;
		modules::CopyCurrentMode(settings, expected);
		CHECK(third.Settings() == expected);
	}

	// A new radio takes over how each mode is set up, but not what belongs to one radio or one signal
	RadioSettings handedOn = settings;
	handedOn.nfm.toneSquelch = 88.5;
	handedOn.recordingFolder = "/iq/{year}";
	handedOn.recordingName = "{time}";
	handedOn.recordOnlyWhenOpen = false;
	for (const modules::RadioMode mode : {modules::RadioMode::Wfm, modules::RadioMode::Nfm, modules::RadioMode::Am,
		modules::RadioMode::Usb, modules::RadioMode::Cw})
	{
		handedOn.mode = mode;
		modules::CurrentModeSettings(handedOn).squelch = -70;
		modules::CurrentModeSettings(handedOn).snapHz = 25'000;
	}
	radio.SetSettings(handedOn);
	RadioModule added(app.context, 4);
	CHECK(added.LoadState(radio.SaveState(), StateUse::NewModule).has_value());
	RadioSettings expected = radio.Settings();
	expected.label = "";
	expected.volume = RadioSettings{}.volume;
	expected.nfm.toneSquelch.reset();
	for (const modules::RadioMode mode : {modules::RadioMode::Usb, modules::RadioMode::Cw, modules::RadioMode::Am,
		modules::RadioMode::Nfm, modules::RadioMode::Wfm})
	{
		expected.mode = mode;
		modules::CurrentModeSettings(expected).squelch.reset();
	}
	CHECK(added.Settings() == expected);
	CHECK(added.Settings().am.detector == modules::AmDetector::Envelope);
	CHECK_EQUAL(added.Settings().wfm.common.highEdge, 75'000.0);
	CHECK_EQUAL(added.Settings().ssb.common.snapHz, 25'000.0);

	// What is missing gets its default, and what is broken changes nothing
	CHECK(!other.LoadState(R"({"volume":)", StateUse::Session).has_value());
	CHECK(other.Settings() == settings);
	CHECK(other.LoadState(R"({"volume":0.5})", StateUse::Session).has_value());
	CHECK(other.Settings() == RadioSettings{.volume = 0.5f});
	// What it doesn't know is ignored
	CHECK(other.LoadState(R"({"ssb":{"common":{"lowEdge":100,"agc":"Off"}}})", StateUse::Session).has_value());
	CHECK_EQUAL(other.Settings().ssb.common.lowEdge, 100.0);
	CHECK(other.Settings().ssb.agc == modules::SsbSettings{}.agc);
}

TEST(RadioAgcKeysSetThePresetsOfTheMode)
{
	const auto check = [](RadioMode mode, const modules::AgcPresets& presets)
	{
		modules::AgcSettings agc{.maxGain = 50, .fixedGain = 30};
		modules::SetAgcSpeed(mode, agc, modules::AgcSpeed::Fast);
		CHECK(agc == (modules::AgcSettings{.hang = presets.fast.hang, .decay = presets.fast.decay, .maxGain = 50,
			.fixedGain = 30}));
		CHECK(modules::AgcSpeedOf(mode, agc) == modules::AgcSpeed::Fast);
		modules::SetAgcSpeed(mode, agc, modules::AgcSpeed::Slow);
		CHECK_EQUAL(agc.hang, presets.slow.hang);
		CHECK_EQUAL(agc.decay, presets.slow.decay);
		CHECK(modules::AgcSpeedOf(mode, agc) == modules::AgcSpeed::Slow);
		// Off changes nothing else
		modules::SetAgcSpeed(mode, agc, modules::AgcSpeed::Off);
		CHECK(!agc.isOn);
		CHECK_EQUAL(agc.decay, presets.slow.decay);
		CHECK(modules::AgcSpeedOf(mode, agc) == modules::AgcSpeed::Off);
		// A value changed by hand lights no key
		agc = {.hang = presets.slow.hang, .decay = 0.3};
		CHECK(!modules::AgcSpeedOf(mode, agc).has_value());
	};
	check(RadioMode::Am, modules::kAmAgcPresets);
	check(RadioMode::Usb, modules::kSsbAgcPresets);
	check(RadioMode::Lsb, modules::kSsbAgcPresets);
	check(RadioMode::Cw, modules::kCwAgcPresets);

	// The defaults: AM and SSB slow, CW fast
	const RadioSettings defaults;
	CHECK(modules::AgcSpeedOf(RadioMode::Am, defaults.am.agc) == modules::AgcSpeed::Slow);
	CHECK(modules::AgcSpeedOf(RadioMode::Usb, defaults.ssb.agc) == modules::AgcSpeed::Slow);
	CHECK(modules::AgcSpeedOf(RadioMode::Cw, defaults.cw.agc) == modules::AgcSpeed::Fast);
	CHECK(modules::CurrentAgc(RadioSettings{.mode = RadioMode::Wfm}) == nullptr);
	CHECK(modules::CurrentAgc(RadioSettings{.mode = RadioMode::Nfm}) == nullptr);
	RadioSettings settings{.mode = RadioMode::Lsb};
	CHECK(modules::CurrentAgc(settings) == &settings.ssb.agc);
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
			if (modules::AgcSettings* agc = modules::CurrentAgc(settings))
				agc->isOn = false;
		}
		settings.mode = mode;
		modules::ResetCurrentMode(settings);
		CHECK_EQUAL(settings.volume, 0.2f);
		for (const RadioMode other : modules::kRadioModes)
		{
			settings.mode = other;
			const bool isReset = other == mode || (isSideband(other) && isSideband(mode));
			CHECK_EQUAL(modules::CurrentModeSettings(settings).squelch.has_value(), !isReset);
			if (const modules::AgcSettings* agc = modules::CurrentAgc(settings))
				CHECK_EQUAL(agc->isOn, isReset);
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

	// The AGC: stops from the lists, gains in whole dB within their ranges, and no hang in AM
	settings = load(R"({"am":{"agc":{"hang":0.5,"decay":0.17,"maxGain":5}},)"
		R"("ssb":{"agc":{"hang":0.33,"decay":7,"maxGain":64.6,"fixedGain":-3}},"cw":{"agc":{"fixedGain":100.4}}})");
	CHECK_EQUAL(settings.am.agc.hang, 0.0);
	CHECK_EQUAL(settings.am.agc.decay, 0.2);
	CHECK_EQUAL(settings.am.agc.maxGain, 20.0f);
	CHECK_EQUAL(settings.ssb.agc.hang, 0.3);
	CHECK_EQUAL(settings.ssb.agc.decay, 5.0);
	CHECK_EQUAL(settings.ssb.agc.maxGain, 65.0f);
	CHECK_EQUAL(settings.ssb.agc.fixedGain, 0.0f);
	CHECK_EQUAL(settings.cw.agc.fixedGain, 100.0f);
	settings.ssb.agc.decay = std::numeric_limits<double>::quiet_NaN();
	settings.ssb.agc.maxGain = std::numeric_limits<float>::infinity();
	radio.SetSettings(settings);
	CHECK_EQUAL(radio.Settings().ssb.agc.decay, 1.0);
	CHECK_EQUAL(radio.Settings().ssb.agc.maxGain, 100.0f);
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

// The largest amplitude of either channel
static float LoudestOf(std::span<const std::complex<float>> audio)
{
	float loudest = 0;
	for (const std::complex<float> sample : audio)
		loudest = std::max({loudest, std::abs(sample.real()), std::abs(sample.imag())});
	return loudest;
}

TEST(RadioChainKeepsTheFadeOutInAnOpenRun)
{
	Station station;
	modules::RadioChain chain(station.Info());
	RadioSettings settings;
	const double offset = kStationFrequency - station.sdrFrequency;
	for (int i = 0; i < 30; ++i)
		chain.Process(station.NextBlock()->Samples(), offset, settings);
	CHECK_EQUAL(chain.AudioRuns().size(), 1u);
	CHECK(chain.AudioRuns()[0].isOpen);
	CHECK_EQUAL(chain.AudioRuns()[0].samples, chain.AudioSamples().size());

	// Another mode fades the station out, and then leaves silence while its filters fill. The switch waits for the
	// end of a piece, so the silence can begin in the next block.
	settings.mode = RadioMode::Nfm;
	std::vector<std::complex<float>> audio;
	std::vector<modules::AudioRun> runs;
	for (int i = 0; i < 2; ++i)
	{
		chain.Process(station.NextBlock()->Samples(), offset, settings);
		audio.insert(audio.end(), chain.AudioSamples().begin(), chain.AudioSamples().end());
		for (const modules::AudioRun& run : chain.AudioRuns())
		{
			if (!runs.empty() && runs.back().isOpen == run.isOpen)
				runs.back().samples += run.samples;
			else
				runs.push_back(run);
		}
	}
	CHECK_EQUAL(runs.size(), 2u);
	CHECK(runs[0].isOpen);
	CHECK(!runs[1].isOpen);
	CHECK_EQUAL(runs[0].samples + runs[1].samples, audio.size());
	const std::span<const std::complex<float>> fade = std::span(audio).first(runs[0].samples);
	CHECK(LoudestOf(fade.first(24)) > 0.5f);
	CHECK(LoudestOf(fade.last(24)) < 0.1f);
	CHECK_EQUAL(LoudestOf(std::span(audio).subspan(runs[0].samples)), 0.0f);
}

// Until the writer has put everything on the disk
static bool WaitForRecordingDisk(modules::RecordingWriter& writer)
{
	const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
	while (std::chrono::steady_clock::now() < end)
	{
		writer.Update();
		const RecordingState state = writer.Status().state;
		if (state != RecordingState::Recording && state != RecordingState::Finishing)
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return false;
}

// As 16-bit stereo, the frames on the fake disk
static size_t RecordedFrames(test::FakeRecordingDiskScope& disk)
{
	const std::scoped_lock lock(disk->mutex);
	return disk->bytes.size() / 4;
}

static std::vector<audio::StereoSample> RecordedAudio(test::FakeRecordingDiskScope& disk)
{
	const std::scoped_lock lock(disk->mutex);
	std::vector<int16_t> components(disk->bytes.size() / 2);
	std::memcpy(components.data(), disk->bytes.data(), 2 * components.size());
	std::vector<audio::StereoSample> audio;
	for (size_t i = 0; i + 1 < components.size(); i += 2)
		audio.push_back({components[i] / 32767.0f, components[i + 1] / 32767.0f});
	return audio;
}

// The audio of so many blocks of the station, give or take a few samples of the resampler
static bool IsAudioOfBlocks(size_t frames, int blockCount)
{
	return std::abs(static_cast<double>(frames) - blockCount * kAudioPerBlock) <= 4;
}

TEST(RadioRecordsTheAudioBeforeTheVolume)
{
	test::FakeRecordingDiskScope disk;
	Station station;
	ProcessorTester tester(station);
	tester.control.settings.volume = 0.5f;
	tester.control.settings.recordOnlyWhenOpen = false;
	tester.Record(true);
	tester.Listen(60);
	tester.Record(false);
	tester.processor.ApplySettings();
	CHECK(WaitForRecordingDisk(tester.recording));
	CHECK_EQUAL(disk->openCount.load(), 1);
	CHECK_EQUAL(disk->finishCount, 1);
	CHECK(disk->spec.format == io::FileFormat::Wav);
	CHECK(disk->spec.sampleFormat == dsp::SampleFormat::Ci16);
	CHECK_EQUAL(disk->spec.sampleRate, 48'000.0);
	CHECK_EQUAL(disk->captures.front().frequency, kStationFrequency);
	CHECK(IsAudioOfBlocks(RecordedFrames(disk), 60));
	const std::vector<audio::StereoSample> audio = RecordedAudio(disk);
	const std::span<const audio::StereoSample> end = std::span(audio).last(10 * kAudioPerBlock);
	CHECK_NEAR(MeasureTone(end), ExpectedLevel(1), 0.01);
	CHECK_NEAR(MeasureTone(end, &audio::StereoSample::right), ExpectedLevel(1), 0.01);
}

TEST(RadioRecordingIsArmedUntilTheRunBegins)
{
	test::FakeRecordingDiskScope disk;
	Station station;
	ProcessorTester tester(station);
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	tester.Record(true);
	tester.processor.ApplySettings();
	tester.recording.Update();
	CHECK(tester.recording.Status().state == RecordingState::Off);
	CHECK_EQUAL(tester.processor.LatestStatus().recording.requestId, 0u);

	tester.processor.StreamStarted(station.Info());
	tester.Listen(5);
	tester.recording.Update();
	CHECK(tester.recording.Status().state == RecordingState::Recording);
	CHECK_EQUAL(tester.processor.LatestStatus().recording.requestId, 1u);
	CHECK(!tester.processor.LatestStatus().recording.isOver);
}

TEST(RadioRecordingEndsWithTheRun)
{
	test::FakeRecordingDiskScope disk;
	Station station;
	ProcessorTester tester(station);
	tester.Record(true);
	tester.Listen(5);
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	CHECK(tester.processor.LatestStatus().recording.isOver);
	CHECK_EQUAL(tester.processor.LatestStatus().recording.requestId, 1u);
	CHECK(WaitForRecordingDisk(tester.recording));
	CHECK(tester.recording.Status().state == RecordingState::Off);
	CHECK_EQUAL(disk->finishCount, 1);

	// The next run doesn't record by itself, although REC hasn't been released yet, also not when the same press
	// comes again with other settings
	tester.control.settings.volume = 0.5f;
	tester.processor.SetControl(tester.control);
	tester.processor.StreamStarted(station.Info());
	tester.Listen(5);
	tester.recording.Update();
	CHECK(tester.recording.Status().state == RecordingState::Off);
	CHECK(tester.processor.LatestStatus().recording.isOver);
	// Another press does
	tester.Record(false);
	tester.Record(true);
	tester.Listen(5);
	tester.recording.Update();
	CHECK(tester.recording.Status().state == RecordingState::Recording);
	CHECK_EQUAL(tester.processor.LatestStatus().recording.requestId, 2u);
	CHECK(!tester.processor.LatestStatus().recording.isOver);
}

TEST(RadioRecordingGoesOnThroughChanges)
{
	test::FakeRecordingDiskScope disk;
	Station station;
	ProcessorTester tester(station);
	tester.control.settings.recordOnlyWhenOpen = false;
	tester.Record(true);
	tester.Listen(5);
	// Another sample rate or decimation
	tester.processor.StreamEnded(dsp::RunEnd::Restarting);
	tester.processor.StreamStarted(station.Info());
	tester.Listen(5);
	// Retuned
	tester.control.frequency += 10e3;
	tester.processor.SetControl(tester.control);
	tester.Listen(5);
	// Another converter
	tester.control.converter = {dsp::Converter::Mixing::SdrPlusLo, 0};
	tester.processor.SetControl(tester.control);
	tester.Listen(5);
	// Lost samples, and a jump in a file
	tester.processor.SamplesLost(1000);
	tester.Listen(5);
	CHECK(!tester.processor.LatestStatus().recording.isOver);

	// A run that should follow can't start
	tester.processor.StreamEnded(dsp::RunEnd::Restarting);
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	CHECK(WaitForRecordingDisk(tester.recording));
	CHECK_EQUAL(disk->openCount.load(), 1);
	CHECK_EQUAL(disk->finishCount, 1);
	CHECK(IsAudioOfBlocks(RecordedFrames(disk), 25));
	CHECK(tester.processor.LatestStatus().recording.isOver);
}

TEST(RadioRecordsOnlyWhileTheSquelchIsOpen)
{
	test::FakeRecordingDiskScope disk;
	Station station;
	ProcessorTester tester(station);
	modules::CurrentModeSettings(tester.control.settings).squelch = -60.0f;
	// Beside the station, where there is nothing
	tester.control.frequency = kStationFrequency + 200e3;
	tester.Record(true);
	tester.Listen(20);
	const auto recorded = [&tester, &disk]
	{
		// The last piece goes to the disk only when the file ends
		tester.Record(false);
		tester.processor.ApplySettings();
		CHECK(WaitForRecordingDisk(tester.recording));
		const size_t frames = RecordedFrames(disk);
		tester.Record(true);
		return frames;
	};
	CHECK_EQUAL(recorded(), 0u);

	// While the squelch opens, and from the moment the audio fades in
	tester.control.frequency = kStationFrequency;
	tester.processor.SetControl(tester.control);
	tester.Listen(20);
	const size_t open = recorded();
	CHECK(open > 15u * kAudioPerBlock);
	CHECK(open < 20u * kAudioPerBlock);

	// Everything, also while it is closed
	tester.control.frequency = kStationFrequency + 200e3;
	tester.control.settings.recordOnlyWhenOpen = false;
	tester.processor.SetControl(tester.control);
	tester.Listen(20);
	CHECK(IsAudioOfBlocks(recorded() - open, 20));
}

TEST(RadioRecordsWithoutAllocating)
{
	test::FakeRecordingDiskScope disk;
	Station station;
	ProcessorTester tester(station);
	modules::CurrentModeSettings(tester.control.settings).squelch = -60.0f;
	uint64_t allocations = 0;
	for (int i = 0; i < 100; ++i)
	{
		// REC pressed and released, the squelch opening and closing, everything recorded or not
		if (i % 10 == 0)
			tester.Record(i % 20 == 0);
		tester.control.frequency = kStationFrequency + (i % 30 < 15 ? 0 : 200e3);
		tester.control.settings.recordOnlyWhenOpen = i % 7 < 4;
		tester.processor.SetControl(tester.control);
		// Only the start of a run may allocate
		if (i == 50)
		{
			tester.processor.StreamEnded(dsp::RunEnd::Restarting);
			tester.processor.StreamStarted(station.Info());
		}
		const base::Ref<dsp::Block> block = station.NextBlock();
		const uint64_t before = test::AllocationCount();
		tester.processor.ApplySettings();
		tester.processor.Process(*block);
		allocations += test::AllocationCount() - before;
		tester.app.audioOut.Play(kAudioPerBlock);
	}
	CHECK_EQUAL(allocations, 0u);
	CHECK(test::UpdateUntil(tester.recording, [&] { return disk->openCount >= 4; }));
}

static bool UpdateRadioUntilState(RadioModule& radio, RecordingState state)
{
	return test::UpdateUntil(radio, [&radio, state] { return radio.GetRecordingStatus().state == state; });
}

// A few blocks, slowly enough for the radio's queue
static void SendStationBlocks(Station& station, int count)
{
	for (int i = 0; i < count; ++i)
	{
		station.stream.Publish(station.NextBlock());
		std::this_thread::sleep_for(std::chrono::milliseconds(3));
	}
}

static std::vector<std::filesystem::path> FilesIn(const std::filesystem::path& folder)
{
	std::vector<std::filesystem::path> files;
	for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(folder))
		files.push_back(entry.path());
	return files;
}

TEST(RadioModuleRecordsIntoAWavFile)
{
	const test::TemporaryFolder folder;
	Station station;
	test::TestContext app;
	RadioModule radio(app.context, 2);
	CHECK(radio.AsRecordable() == &radio);
	radio.SetRecordingFolder(folder.Path() / "old");
	CHECK(radio.RecordingFolder() == folder.Path() / "old");
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	radio.SetRecording(true);
	radio.Update();
	CHECK(radio.GetRecordingStatus().state == RecordingState::Armed);
	CHECK_EQUAL(radio.GetRecordingStatus().requestId, 1u);
	// Until it begins, it can still go somewhere else. The folder is made by the recording.
	radio.SetRecordingFolder(folder.Path() / "new");
	radio.Update();

	station.Begin();
	SendStationBlocks(station, 20);
	CHECK(UpdateRadioUntilState(radio, RecordingState::Recording));
	CHECK(test::UpdateUntil(radio, [&radio] { return !radio.GetRecordingStatus().fileName.View().empty(); }));
	CHECK(!std::filesystem::exists(folder.Path() / "old"));
	CHECK(radio.GetRecordingStatus().fileName.View().ends_with(" UTC WFM 98.7 MHz.wav"));
	// Stopping finishes the file and releases REC
	station.End();
	CHECK(UpdateRadioUntilState(radio, RecordingState::Off));
	CHECK_EQUAL(radio.GetRecordingStatus().requestId, 1u);
	const std::vector<std::filesystem::path> files = FilesIn(folder.Path() / "new");
	CHECK_EQUAL(files.size(), 1u);
	const uintmax_t size = std::filesystem::file_size(files.at(0));
	CHECK(size > 80 + 10u * kAudioPerBlock * 4);
	// The header has the size of the samples
	std::ifstream file(files.at(0), std::ios::binary);
	file.seekg(76);
	uint32_t dataSize = 0;
	file.read(reinterpret_cast<char*>(&dataSize), sizeof(dataSize));
	CHECK_EQUAL(dataSize, size - 80);

	// The next Play doesn't record by itself
	station.Begin();
	SendStationBlocks(station, 5);
	radio.Update();
	CHECK(radio.GetRecordingStatus().state == RecordingState::Off);
	// Pressed during a run, it records at once
	radio.SetRecording(true);
	SendStationBlocks(station, 5);
	CHECK(UpdateRadioUntilState(radio, RecordingState::Recording));
	CHECK_EQUAL(radio.GetRecordingStatus().requestId, 2u);
	// Released, it finishes the file
	radio.SetRecording(false);
	CHECK(UpdateRadioUntilState(radio, RecordingState::Off));
	CHECK_EQUAL(FilesIn(folder.Path() / "new").size(), 2u);
	station.End();
}

TEST(RadioModuleNamesItsRecordings)
{
	const test::TemporaryFolder folder;
	Station station;
	test::TestContext app;
	RadioModule radio(app.context, 2);
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	station.Begin();
	const auto record = [&](const char* pattern)
	{
		RadioSettings settings = radio.Settings();
		settings.recordingFolder = folder.Path();
		settings.recordingName = pattern;
		radio.SetSettings(settings);
		radio.SetRecording(true);
		SendStationBlocks(station, 5);
		CHECK(test::UpdateUntil(radio, [&radio] { return !radio.GetRecordingStatus().fileName.IsEmpty(); }));
		const std::string name(radio.GetRecordingStatus().fileName.View());
		radio.SetRecording(false);
		CHECK(UpdateRadioUntilState(radio, RecordingState::Off));
		return name;
	};
	// It has no format to tell: that of a WAV file is always the same
	CHECK_EQUAL(record("{label} {mode} {freq} {rate} {format}"), "Radio 2 WFM 98.7 MHz 48k {format}.wav");
	// An empty field shows the default pattern
	CHECK(record("").ends_with(" UTC WFM 98.7 MHz.wav"));

	RadioSettings settings = radio.Settings();
	settings.recordingName = test::PatternOfAllMacros(radio);
	settings.recordingFolder = folder.Path() / "all" / settings.recordingName;
	radio.SetSettings(settings);
	radio.SetRecording(true);
	SendStationBlocks(station, 5);
	CHECK(UpdateRadioUntilState(radio, RecordingState::Recording));
	station.End();
	CHECK(UpdateRadioUntilState(radio, RecordingState::Off));
	test::CheckAllMacrosAreFilledIn(folder.Path() / "all");
}

TEST(RadioModuleStopsWhenItCantWrite)
{
	const test::TemporaryFolder folder;
	Station station;
	test::TestContext app;
	RadioModule radio(app.context, 1);
	radio.SetRecordingFolder(folder.Write("file", "x") / "below");
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	radio.SetRecording(true);
	station.Begin();
	SendStationBlocks(station, 5);
	CHECK(UpdateRadioUntilState(radio, RecordingState::Failed));
	CHECK(radio.GetRecordingStatus().error.View().ends_with(", stopped"));
	// REC was released, so that the next press is a new one. That arms it again until its file begins.
	radio.SetRecording(true);
	CHECK(radio.GetRecordingStatus().state == RecordingState::Armed);
	CHECK_EQUAL(radio.GetRecordingStatus().requestId, 2u);
	// The failure of the file before can't release it. A block that was still waiting may begin its own file, though,
	// which then fails by itself.
	bool wasReleased = false;
	for (int i = 0; i < 20; ++i)
	{
		radio.Update();
		wasReleased |= radio.GetRecordingStatus().state == RecordingState::Off;
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(!wasReleased);
	SendStationBlocks(station, 5);
	CHECK(UpdateRadioUntilState(radio, RecordingState::Failed));
	station.End();
}

// For the status bar, what waits for the disk counts like the radio's queue
TEST(RadioModuleCountsWhatWaitsForItsDisk)
{
	test::FakeRecordingDiskScope disk;
	Station station;
	test::TestContext app;
	app.context.openRecordingFile = test::OpenFakeRecordingFile;
	RadioModule radio(app.context, 1);
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	disk->isHeld = true;
	radio.SetRecording(true);
	station.Begin();
	// Two of the 4 s that the buffer holds, less what the disk thread has in hand, and what a slow radio may lose
	SendStationBlocks(station, 200);
	CHECK(test::UpdateUntil(radio, [&radio] { return radio.Health().fill > 0.1f; }));
	disk->isHeld = false;
	station.End();
	CHECK(UpdateRadioUntilState(radio, RecordingState::Off));
	CHECK_EQUAL(disk->finishCount, 1);
	CHECK_EQUAL(radio.Health().fill, 0.0f);
}

// What the disk lost belongs to one run, like the losses of the queue
TEST(RadioModuleForgetsTheLossesOfItsDiskWithTheRun)
{
	test::FakeRecordingDiskScope disk;
	Station station;
	test::TestContext app;
	app.context.openRecordingFile = test::OpenFakeRecordingFile;
	RadioModule radio(app.context, 1);
	radio.SetInput(&station.stream);
	radio.SetCenter(kStationFrequency, {});
	disk->isHeld = true;
	radio.SetRecording(true);
	station.Begin();
	CHECK(test::UpdateUntil(radio, [&]
	{
		SendStationBlocks(station, 10);
		return radio.GetRecordingStatus().lostSamples > 0;
	}));
	CHECK(radio.Health().gaps > 0);
	disk->isHeld = false;
	station.End();
	CHECK(UpdateRadioUntilState(radio, RecordingState::Off));
	CHECK(radio.Health().gaps > 0);

	station.Begin();
	radio.Update();
	CHECK_EQUAL(radio.Health().gaps, 0u);
	CHECK_EQUAL(radio.Health().lostSeconds, 0.0);
	station.End();
}

TEST(RadioModuleFinishesItsRecordingWhenItIsClosed)
{
	const test::TemporaryFolder folder;
	Station station;
	test::TestContext app;
	auto radio = std::make_unique<RadioModule>(app.context, 1);
	radio->SetRecordingFolder(folder.Path());
	radio->SetInput(&station.stream);
	radio->SetCenter(kStationFrequency, {});
	radio->SetRecording(true);
	station.Begin();
	SendStationBlocks(station, 20);
	CHECK(UpdateRadioUntilState(*radio, RecordingState::Recording));
	radio->Close();
	CHECK(test::UpdateUntil(*radio, [&radio] { return radio->IsClosed(); }));
	radio.reset();
	const std::vector<std::filesystem::path> files = FilesIn(folder.Path());
	CHECK_EQUAL(files.size(), 1u);
	CHECK(std::filesystem::file_size(files.at(0)) > 80 + 10u * kAudioPerBlock * 4);
	station.End();
}
