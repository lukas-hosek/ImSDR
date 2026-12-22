// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/ProcessingThread.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "modules/sources/rtlsdr/RtlSdrLibrary.hpp"
#include "modules/sources/rtlsdr/RtlSdrSource.hpp"
#include "support/AllocationCounter.hpp"
#include "support/FakeRtlSdr.hpp"
#include "support/StreamCollector.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <cmath>
#include <filesystem>
#include <functional>
#include <iterator>

// Only what differs from the HackRF: HackRfSourceTest covers what all SDRs share

using namespace std::chrono_literals;
using dsp::RunEnd;
using modules::IqStreamKind;
using modules::RtlSdrSettings;
using modules::RtlSdrSource;
using modules::SourceState;
using test::RtlSdrDesk;
using test::StreamCollector;

static const std::string kRtlSdrSerial = "00000001";
constexpr int kRtlSdrBlockSamples = test::FakeRtlSdrDevice::kTransferSamples;
// The first ones of a run may have gaps, so they are thrown away
constexpr int kSkippedTransfers = 4;

static void UpdateUntil(RtlSdrSource& source, const std::function<bool()>& isDone)
{
	CHECK(test::UpdateUntil(source, isDone));
}

static void UpdateUntil(RtlSdrSource& source, SourceState state)
{
	UpdateUntil(source, [&source, state] { return source.GetStatus().state == state; });
}

static void CloseAndWait(RtlSdrSource& source)
{
	source.Close();
	UpdateUntil(source, [&source] { return source.IsClosed(); });
}

// A stick that is plugged in, and the thread that works with it
struct RtlSdrTester
{
	// Until the source has made as many calls as these, and checks that they were the same
	void Expect(RtlSdrSource& source, const std::vector<std::string>& calls)
	{
		std::vector<std::string> made;
		UpdateUntil(source, [&]
		{
			std::ranges::copy(desk.TakeCalls(), std::back_inserter(made));
			return made.size() >= calls.size();
		});
		CHECK(made == calls);
	}

	void Change(RtlSdrSource& source, const std::function<void(RtlSdrSettings&)>& edit,
		const std::vector<std::string>& calls)
	{
		RtlSdrSettings settings = source.Settings();
		edit(settings);
		source.SetSettings(settings);
		Expect(source, calls);
	}

	RtlSdrDesk desk{{kRtlSdrSerial}};
	modules::RtlSdrControl control{std::make_unique<test::FakeRtlSdrLibrary>(desk), 20ms};
};

static std::vector<std::byte> SentBytes(int firstTransfer, int count)
{
	std::vector<std::byte> bytes;
	for (int i = 0; i < count; ++i)
	{
		const std::vector<uint8_t> samples = test::FakeRtlSdrDevice::Transfer(firstTransfer + i);
		std::ranges::copy(std::as_bytes(std::span(samples)), std::back_inserter(bytes));
	}
	return bytes;
}

TEST(RtlSdrProviderTellsEqualSticksApart)
{
	RtlSdrDesk desk({"00000001", "00000001 #2", "7"});
	modules::RtlSdrProvider provider(std::make_unique<test::FakeRtlSdrLibrary>(desk));
	const std::vector<modules::SourceDevice> devices = provider.Devices();
	CHECK_EQUAL(devices.size(), 3u);
	CHECK_EQUAL(devices[0].label, "RTL-SDR · 0001");
	CHECK_EQUAL(devices[1].id, "00000001 #2");
	CHECK_EQUAL(devices[1].label, "RTL-SDR · 0001 #2");
	CHECK_EQUAL(devices[2].label, "RTL-SDR · 7");
	CHECK_EQUAL(provider.Name(), "RTL-SDR");
	test::TestContext app;
	CHECK_EQUAL(provider.Create(app.context, "00000001 #2")->TypeId(), "rtlsdr");

	using Serials = std::vector<std::string>;
	CHECK((modules::DistinctRtlSdrSerialNumbers({"00000001", "77", "00000001", "", "00000001", "77"}) ==
		Serials{"00000001", "77", "00000001 #2", "", "00000001 #3", "77 #2"}));
	// These can't be asked for theirs, and so not be used
	CHECK((modules::DistinctRtlSdrSerialNumbers({"", "", "77"}) == Serials{"", "", "77"}));
	CHECK(modules::DistinctRtlSdrSerialNumbers({}).empty());
}

TEST(RtlSdrTunersOtherThanTheKnownOnesAreRefused)
{
	const auto known = modules::IdentifyRtlSdrTuner("R820T", "Realtek", "RTL2838UHIDIR");
	CHECK(known.has_value() && known->name == "R820T" && !known->hasUpconverter);
	const auto blogV4 = modules::IdentifyRtlSdrTuner("R828D", "RTLSDRBlog", "Blog V4");
	CHECK(blogV4.has_value() && blogV4->name == "R828D" && blogV4->hasUpconverter);
	CHECK_EQUAL(modules::IdentifyRtlSdrTuner("R828D", "Realtek", "RTL2838UHIDIR").error(),
		"This RTL-SDR has a tuner that ImSDR doesn't support: R828D");
	CHECK_EQUAL(modules::IdentifyRtlSdrTuner("", "Realtek", "RTL2838UHIDIR").error(),
		"This RTL-SDR has a tuner that ImSDR doesn't know");

	RtlSdrTester tester;
	tester.desk.chip = "E4000";
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	source.Start();
	UpdateUntil(source, SourceState::Stopped);
	CHECK_EQUAL(source.GetStatus().error.View(), "This RTL-SDR has a tuner that ImSDR doesn't support: E4000");
	CHECK_EQUAL(tester.desk.openCount, 0);
	CloseAndWait(source);
}

TEST(RtlSdrDeliversWhatItReceives)
{
	RtlSdrTester tester;
	tester.desk.countAllocations = test::AllocationCount;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	// Nobody asks it anything before the first start
	CHECK_EQUAL(source.GetStatus().device.View(), "RTL-SDR");
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, SourceState::Running);
	CHECK_EQUAL(source.GetStatus().device.View(), "RTL-SDR · R820T tuner");
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"open " + kRtlSdrSerial, "frequency 100000000",
		"rate 2400000", "filter 2430000", "gain 207", "bias-t off", "start"}));
	UpdateUntil(source, [&record] { return record.TotalSamples() >= 20 * kRtlSdrBlockSamples; });
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"stop", "bias-t off"}));
	CHECK_EQUAL(tester.desk.openCount, 0);
	CHECK_EQUAL(source.GetStatus().device.View(), "RTL-SDR · R820T tuner");
	CloseAndWait(source);
	record.Close();

	const StreamCollector::Run run = record.Runs()[0];
	CHECK(run.stream.format == dsp::SampleFormat::Cu8);
	CHECK_EQUAL(run.stream.sampleRate, 2.4e6);
	CHECK_EQUAL(run.stream.effectiveBits, 8.0f);
	CHECK_EQUAL(run.lostSamples, 0u);
	CHECK(run.bytes == SentBytes(kSkippedTransfers, static_cast<int>(run.blocks.size())));
	for (size_t i = 0; i < run.blocks.size(); ++i)
	{
		CHECK_EQUAL(run.blocks[i].firstSample, i * kRtlSdrBlockSamples);
		CHECK_EQUAL(run.blocks[i].centerFrequency, 100e6);
		CHECK(!run.blocks[i].samplesLost && !run.blocks[i].mirrored && !run.blocks[i].retuned);
	}
	CHECK_EQUAL(source.GetStatus().hardwareGaps, 0u);
	CHECK_EQUAL(tester.desk.allocationCount, 0u);
}

TEST(RtlSdrSendsOnlyWhatIsNew)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.TakeCalls();
	tester.Change(source, [](RtlSdrSettings& settings) { settings.gain = 402; }, {"gain 402"});
	tester.Change(source, [](RtlSdrSettings& settings) { settings.filterWidth = 2.1e6; }, {"filter 1700000"});
	tester.Change(source, [](RtlSdrSettings& settings) { settings.filterWidth = 6e6; }, {"filter 6000000"});
	tester.Change(source, [](RtlSdrSettings& settings) { settings.ppm = 10; }, {"frequency 99999000"});
	CHECK_EQUAL(source.CenterFrequency(), 100e6);
	tester.Change(source, [](RtlSdrSettings& settings) { settings.dcBlock = false; }, {});
	tester.Change(source, [](RtlSdrSettings& settings) { settings.biasTee = true; }, {"bias-t on"});
	source.Tune(200e6, {});
	tester.Expect(source, {"frequency 199998000"});
	UpdateUntil(source, [&record] { return !record.Runs().empty(); });
	CHECK_EQUAL(record.Runs().size(), 1u);

	// The device stays open between two runs, and what it knows is still true. Except for the Bias-T, which every run
	// switches off at its end.
	tester.Change(source, [](RtlSdrSettings& settings) { settings.decimation = 4; },
		{"stop", "bias-t off", "bias-t on", "start"});
	CHECK_EQUAL(source.SampleRate(), 600e3);
	tester.Change(source, [](RtlSdrSettings& settings) { settings.sampleRate = 0.96e6; },
		{"stop", "bias-t off", "rate 960000", "bias-t on", "start"});
	UpdateUntil(source, [&record] { return record.Runs().size() == 3 && !record.Runs().back().blocks.empty(); });
	source.Stop();
	tester.Expect(source, {"stop", "bias-t off"});
	UpdateUntil(source, SourceState::Stopped);

	// A device that was closed forgets everything
	source.Start();
	tester.Expect(source, {"open " + kRtlSdrSerial, "frequency 199998000", "rate 960000", "filter 6000000", "gain 402",
		"bias-t on", "start"});
	CloseAndWait(source);
	record.Close();
	const std::vector<StreamCollector::Run> runs = record.Runs();
	CHECK_EQUAL(runs.size(), 4u);
	for (size_t i = 0; i < runs.size(); ++i)
		CHECK(runs[i].ends == std::vector<RunEnd>({i < 2 ? RunEnd::Restarting : RunEnd::Stopped}));
	CHECK(runs[1].stream.format == dsp::SampleFormat::Cf32);
	CHECK_EQUAL(runs[2].stream.sampleRate, 240e3);
}

// Compares the frequency of each block with the one it was received at, which is in its samples
class FrequencyChecker final : public modules::IBlockProcessor
{
public:
	void ApplySettings() override {}
	void StreamStarted(const dsp::StreamInfo&) override {}
	void Process(const dsp::Block& block) override
	{
		const dsp::BlockInfo& info = block.Info();
		const double received = std::to_integer<int>(block.Bytes()[0]) * 1e6;
		wrongCount += info.centerFrequency != info.converter.ToRf(received) ? 1 : 0;
		if (info.centerFrequency == latest)
			return;
		if (info.retuned)
			++retunedCount;
		latest = info.centerFrequency;
	}
	void SamplesLost(uint64_t) override {}
	void StreamEnded(RunEnd) override {}

	std::atomic<double> latest = 0;
	std::atomic<int> retunedCount = 0; // blocks with a new frequency that are marked for it
	std::atomic<int> wrongCount = 0;
};

// A call that tunes returns long after the new frequency has arrived. With the tuner, that is after 70 % of its time,
// and on HF after 30 %.
static void CheckFrequencyMarks(
	std::chrono::milliseconds timeUntilTuned, std::chrono::milliseconds timeAfterTuned, double first, double step)
{
	RtlSdrTester tester;
	tester.desk.timeUntilTuned = timeUntilTuned;
	tester.desk.timeAfterTuned = timeAfterTuned;
	tester.desk.timeToWakeUp = 100ms;
	tester.desk.isSendingFrequency = true;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	source.Tune(first, {});
	FrequencyChecker checker;
	modules::ProcessingThread thread(checker, "checker");
	thread.SetInput(&source.RecordStream(), 500ms);
	source.Start();
	UpdateUntil(source, [&checker, first] { return checker.latest == first; });
	CHECK_EQUAL(checker.wrongCount, 0);
	// Without a break, as while the user drags the picture, and at last after a pause, when the device is slow to answer
	for (int change = 1; change <= 4; ++change)
	{
		if (change == 4)
			std::this_thread::sleep_for(timeAfterTuned + 2 * test::FakeRtlSdrDevice::kPause);
		const double frequency = first + change * step;
		source.Tune(frequency, {});
		UpdateUntil(source, [&checker, frequency] { return checker.latest == frequency; });
	}
	CHECK_EQUAL(checker.retunedCount, 4);
	// Only what the frequencies are called changes, so it holds as soon as the call before has returned
	source.Tune(first + 4 * step, {.mixing = dsp::Converter::Mixing::LoMinusSdr, .loFrequency = 1e9});
	const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
	UpdateUntil(source, [&] { return checker.latest == 1e9 - first - 4 * step; });
	CHECK(std::chrono::steady_clock::now() - begin < timeAfterTuned + 20ms);
	source.Close();
	thread.Close();
	UpdateUntil(source, [&] { return source.IsClosed() && thread.IsClosed(); });
	// There is a block every millisecond, so each change would otherwise leave about 60 with the wrong frequency, or
	// 100 after the pause
	CHECK(checker.wrongCount < 4 * 20);
}

TEST(RtlSdrMarksBlocksWithTheFrequencyTheyWereReceivedAt)
{
	CheckFrequencyMarks(140ms, 60ms, 100e6, 10e6);
}

TEST(RtlSdrMarksBlocksOnHfWithTheFrequencyTheyWereReceivedAt)
{
	CheckFrequencyMarks(60ms, 140ms, 2e6, 5e6);
}

TEST(RtlSdrReceivesHfPastItsTuner)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	StreamCollector record(source.RecordStream());
	const auto waitForRun = [&](size_t count)
	{
		UpdateUntil(source, [&] { return record.Runs().size() == count && !record.Runs().back().blocks.empty(); });
	};
	source.Start();
	waitForRun(1);
	tester.desk.TakeCalls();

	source.Tune(7e6, {});
	CHECK(source.IsDirectSampling());
	tester.Expect(source, {"stop", "bias-t off", "direct-sampling on", "frequency 7000000", "start"});
	waitForRun(2);
	// The tuner isn't there to take them, but gets the latest ones when it is
	tester.Change(source, [](RtlSdrSettings& settings) { settings.gain = 402; }, {});
	tester.Change(source, [](RtlSdrSettings& settings) { settings.filterWidth = 2.1e6; }, {});
	source.Tune(26.4e6, {});
	tester.Expect(source, {"frequency 26400000"});
	tester.Change(source, [](RtlSdrSettings& settings) { settings.sampleRate = 3.2e6; },
		{"stop", "bias-t off", "rate 3200000", "start"});
	waitForRun(3);

	source.Tune(26.5e6, {});
	CHECK(!source.IsDirectSampling());
	tester.Expect(source, {"stop", "bias-t off", "frequency 26500000", "direct-sampling off", "filter 1700000",
		"gain 402", "start"});
	waitForRun(4);
	source.Tune(100e6, {});
	tester.Expect(source, {"frequency 100000000"});
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	tester.desk.TakeCalls();

	// From the start
	source.Tune(1e6, {});
	source.Start();
	waitForRun(5);
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"open " + kRtlSdrSerial, "direct-sampling on",
		"frequency 1000000", "rate 3200000", "bias-t off", "start"}));
	CloseAndWait(source);
	record.Close();
	const std::vector<StreamCollector::Run> runs = record.Runs();
	const double firstFrequencies[] = {100e6, 7e6, 26.4e6, 26.5e6, 1e6};
	for (size_t i = 0; i < runs.size(); ++i)
	{
		CHECK_EQUAL(runs[i].blocks[0].centerFrequency, firstFrequencies[i]);
		CHECK(runs[i].ends == std::vector<RunEnd>({i < 3 ? RunEnd::Restarting : RunEnd::Stopped}));
	}
}

TEST(RtlSdrEndsUpWhereItWasTunedLast)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	StreamCollector record(source.RecordStream());
	const auto waitUntilAt = [&](double frequency)
	{
		UpdateUntil(source, [&]
		{
			const std::vector<StreamCollector::Run> runs = record.Runs();
			return !runs.empty() && !runs.back().blocks.empty() && runs.back().ends.empty() &&
				runs.back().blocks.back().centerFrequency == frequency;
		});
		CHECK(source.GetStatus().state == SourceState::Running);
	};
	// While it starts
	source.Start();
	source.Tune(7e6, {});
	waitUntilAt(7e6);
	// Again and again, while it restarts
	for (int i = 0; i < 40; ++i)
	{
		source.Tune(i % 3 == 0 ? 90e6 : 8e6 + i, {});
		std::this_thread::sleep_for(std::chrono::milliseconds(i % 5));
		source.Update();
	}
	source.Tune(9e6, {});
	waitUntilAt(9e6);
	source.Tune(91e6, {});
	source.Tune(10e6, {});
	source.Tune(92e6, {});
	waitUntilAt(92e6);
	const std::vector<std::string> calls = tester.desk.TakeCalls();
	CHECK_EQUAL(std::ranges::count(calls, "open " + kRtlSdrSerial), 1);

	// A stop is final, also while it restarts
	source.Tune(7e6, {});
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	CloseAndWait(source);
	record.Close();
}

TEST(RtlSdrLeavesHfWithoutEndingARadiosRecording)
{
	const test::TemporaryFolder folder;
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	test::TestContext app;
	modules::RadioModule radio(app.context, 1);
	radio.SetRecordingFolder(folder.Path());
	radio.SetInput(&source.DspStream());
	radio.SetCenter(100e6, {});
	radio.SetRecording(true);
	source.Start();
	const auto fileSize = [&folder]
	{
		uintmax_t size = 0;
		for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(folder.Path()))
			size += entry.file_size();
		return size;
	};
	const auto waitForMore = [&]
	{
		const uintmax_t enough = fileSize() + 40'000;
		UpdateUntil(source, [&]
		{
			radio.Update();
			return fileSize() > enough;
		});
		CHECK(radio.GetRecordingStatus().state == modules::RecordingStatus::State::Recording);
	};
	waitForMore();
	source.Tune(7e6, {});
	UpdateUntil(source, [&source] { return source.GetStatus().state == SourceState::Running; });
	waitForMore();
	source.Tune(100e6, {});
	waitForMore();
	CloseAndWait(source);
	radio.Close();
	CHECK(test::UpdateUntil(radio, [&radio] { return radio.IsClosed(); }));
	CHECK_EQUAL(std::ranges::distance(std::filesystem::directory_iterator(folder.Path())), 1);
}

TEST(RtlSdrGoesByTheFrequencyOfItsTuner)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	// An upconverter for HF: 7 MHz arrive at 132 MHz
	source.Tune(132e6, {.mixing = dsp::Converter::Mixing::SdrMinusLo, .loFrequency = 125e6});
	CHECK_EQUAL(source.CenterFrequency(), 7e6);
	CHECK(!source.IsDirectSampling());
	// And a downconverter, whose signal is on HF
	source.Tune(10e6, {.mixing = dsp::Converter::Mixing::SdrPlusLo, .loFrequency = 144e6});
	CHECK_EQUAL(source.CenterFrequency(), 154e6);
	CHECK(source.IsDirectSampling());
	source.SetLock("Baseband");
	source.Tune(100e6, {});
	CHECK(source.IsDirectSampling());
	CloseAndWait(source);
}

TEST(RtlSdrWithAnUpconverterReceivesHfWithItsTuner)
{
	RtlSdrTester tester;
	tester.desk.chip = "R828D";
	tester.desk.manufacturer = "RTLSDRBlog";
	tester.desk.product = "Blog V4";
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	source.Tune(7e6, {});
	source.Start();
	UpdateUntil(source, SourceState::Running);
	CHECK(!source.IsDirectSampling());
	CHECK_EQUAL(source.GetStatus().device.View(), "RTL-SDR · R828D tuner");
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"open " + kRtlSdrSerial, "frequency 7000000",
		"rate 2400000", "filter 2430000", "gain 207", "bias-t off", "start"}));
	source.Tune(100e6, {});
	tester.Expect(source, {"frequency 100000000"});
	source.Tune(8e6, {});
	tester.Expect(source, {"frequency 8000000"});
	tester.Change(source, [](RtlSdrSettings& settings) { settings.gain = 402; }, {"gain 402"});
	CloseAndWait(source);
}

TEST(RtlSdrSwitchesItsBiasTeeOffAfterAFailure)
{
	for (const char* const failing : {"frequency", "rate", "filter", "gain", "start"})
	{
		RtlSdrTester tester;
		RtlSdrSource source(tester.control, kRtlSdrSerial);
		source.SetSettings({.biasTee = true});
		tester.desk.FailAt(failing);
		source.Start();
		UpdateUntil(source, SourceState::Stopped);
		CHECK_EQUAL(source.GetStatus().error.View(), std::string(failing) + " failed");
		CHECK_EQUAL(tester.desk.TakeCalls().back(), "bias-t off");
		CHECK_EQUAL(tester.desk.openCount, 0);

		// It works again after that, and may fail later
		tester.desk.FailAt("");
		source.Start();
		UpdateUntil(source, SourceState::Running);
		CHECK(source.GetStatus().error.IsEmpty());
		CHECK_EQUAL(tester.desk.TakeCalls().size(), 7u);
		tester.desk.FailAt("gain");
		source.SetSettings({.gain = 0, .biasTee = true});
		tester.Expect(source, {"gain 0", "stop", "bias-t off"});
		UpdateUntil(source, SourceState::Stopped);
		CHECK_EQUAL(source.GetStatus().error.View(), "gain failed");
		CloseAndWait(source);
	}
}

// Most sticks have the same serial number. Which one has it, and which has it with a #2, follows from their order.
TEST(RtlSdrNeverPowersTheAntennaOfAnotherStick)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	const std::string second = kRtlSdrSerial + " #2";
	const auto waitForScan = [&](bool isSecondThere)
	{
		UpdateUntil(source, [&] { return tester.control.IsPresent(second) == isSecondThere; });
		source.Update();
	};
	const RtlSdrSettings settings = {.gain = 402, .biasTee = true};
	const RtlSdrSettings withoutBiasTee = {.gain = 402};

	// The first of two is unplugged while it receives
	tester.desk.Plug(second);
	waitForScan(true);
	source.SetSettings(settings);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.hasStalled = true;
	tester.desk.Unplug(second);
	UpdateUntil(source, SourceState::Stopped);
	CHECK(source.Settings() == withoutBiasTee);
	tester.desk.hasStalled = false;
	tester.desk.TakeCalls();
	source.Start();
	UpdateUntil(source, SourceState::Running);
	const std::vector<std::string> calls = tester.desk.TakeCalls();
	CHECK(std::ranges::contains(calls, "bias-t off") && !std::ranges::contains(calls, "bias-t on"));

	// While it receives, the open one is still the same. Afterwards nobody knows which one gets opened.
	source.SetSettings(settings);
	tester.desk.Plug(second);
	waitForScan(true);
	CHECK(source.Settings() == settings);
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	CHECK(source.Settings() == withoutBiasTee);

	// Nothing receives
	source.SetSettings(settings);
	tester.desk.Unplug(second);
	waitForScan(false);
	CHECK(source.Settings() == withoutBiasTee);
	// The only one is swapped for another
	source.SetSettings(settings);
	tester.desk.Unplug(kRtlSdrSerial);
	UpdateUntil(source, SourceState::Unavailable);
	CHECK(source.Settings() == withoutBiasTee);
	tester.desk.Plug(kRtlSdrSerial);
	UpdateUntil(source, SourceState::Stopped);

	// It is the user's choice as long as nothing is plugged in or unplugged, also after a failure
	source.SetSettings(settings);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.hasStalled = true;
	UpdateUntil(source, SourceState::Stopped);
	CHECK(source.Settings() == settings);
	CloseAndWait(source);
}

TEST(RtlSdrLeavesAGapForWhatWasLost)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	source.SetSettings({.sampleRate = 0.96e6}); // the fewest transfers until a loss is certain
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() >= 100 * kRtlSdrBlockSamples; });
	tester.desk.transfersToLose = 3;
	UpdateUntil(source, [&source] { return source.GetStatus().hardwareGaps == 1; });
	CHECK_NEAR(source.GetStatus().longestHardwareGap, 3 * kRtlSdrBlockSamples / 0.96e6, 1e-6);
	tester.desk.transfersToLose = 2;
	UpdateUntil(source, [&source] { return source.GetStatus().hardwareGaps == 2; });
	CHECK_NEAR(source.GetStatus().longestHardwareGap, 3 * kRtlSdrBlockSamples / 0.96e6, 1e-6);
	const uint64_t enough = record.TotalSamples() + 5 * kRtlSdrBlockSamples;
	UpdateUntil(source, [&record, enough] { return record.TotalSamples() >= enough; });
	CHECK_EQUAL(record.Runs()[0].lostSamples, 5u * kRtlSdrBlockSamples);

	// The next run counts from zero
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	CHECK_EQUAL(source.GetStatus().hardwareGaps, 0u);
	CHECK_EQUAL(source.GetStatus().longestHardwareGap, 0.0);
	CloseAndWait(source);
	record.Close();
}

TEST(RtlSdrIsOpenOnlyWhileItReceives)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	tester.desk.Unplug(kRtlSdrSerial);
	UpdateUntil(source, SourceState::Unavailable);
	CHECK_EQUAL(source.GetStatus().error.View(), "The RTL-SDR isn't connected");
	tester.desk.Plug(kRtlSdrSerial);
	UpdateUntil(source, SourceState::Stopped);
	const std::chrono::steady_clock::time_point later = std::chrono::steady_clock::now() + 200ms;
	UpdateUntil(source, [later] { return std::chrono::steady_clock::now() >= later; });
	CHECK(tester.desk.TakeCalls().empty());

	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.Unplug(kRtlSdrSerial);
	UpdateUntil(source, SourceState::Unavailable);
	CHECK_EQUAL(source.Report().error.View(), "The RTL-SDR was unplugged");
	CHECK_EQUAL(tester.desk.openCount, 0);
	CloseAndWait(source);
}

TEST(LockedRtlSdrKeepsItsStream)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	source.SetLock("Baseband");
	const RtlSdrSettings wanted = {.gain = 402, .biasTee = true, .dcBlock = false, .sampleRate = 3.2e6,
		.filterWidth = 2.1e6, .decimation = 8, .ppm = 5};
	source.SetSettings(wanted);
	source.Tune(200e6, {});
	CHECK((source.Settings() == RtlSdrSettings{.gain = 402, .biasTee = true, .dcBlock = false}));
	CHECK_EQUAL(source.CenterFrequency(), 100e6);
	source.SetLock("");
	source.SetSettings(wanted);
	CHECK(source.Settings() == wanted);
	CloseAndWait(source);
}

TEST(RtlSdrStaysWithinItsTuner)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	CHECK_EQUAL(source.GetTunableRange().lowest, -0.7e6);
	CHECK_EQUAL(source.GetTunableRange().highest, 1767.2e6);
	source.Tune(0, {});
	CHECK_EQUAL(source.CenterFrequency(), 0.5e6);
	source.Tune(5e9, {});
	CHECK_EQUAL(source.CenterFrequency(), 1766e6);
	CloseAndWait(source);
}

TEST(RtlSdrStateSurvivesSaving)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	RtlSdrSettings settings = {.gain = 87, .biasTee = true, .dcBlock = false, .sampleRate = 1.2e6,
		.filterWidth = 2.1e6, .decimation = 2, .ppm = 1.5};
	source.SetSettings(settings);
	RtlSdrSource copy(tester.control, kRtlSdrSerial);
	CHECK(copy.LoadState(source.SaveState(), modules::StateUse::Session).has_value());
	// The Bias-T is never saved, and what a file says about it is ignored
	settings.biasTee = false;
	CHECK(copy.Settings() == settings);
	CHECK(copy.LoadState("{\"biasTee\": true, \"gain\": 200}", modules::StateUse::Session).has_value());
	CHECK((copy.Settings() == RtlSdrSettings{.gain = 197}));
	CHECK(!copy.LoadState("{\"gain\": \"loud\"}", modules::StateUse::Session).has_value());
	CloseAndWait(source);
	CloseAndWait(copy);
}

TEST(RtlSdrDescribesItsSettings)
{
	RtlSdrTester tester;
	RtlSdrSource source(tester.control, kRtlSdrSerial);
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Dsp), "RTL-SDR, gain 20.7 dB, DC block");
	source.SetSettings({.gain = 480, .biasTee = true, .dcBlock = false});
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Dsp), "RTL-SDR, gain 48.0 dB, Bias-T");
	source.Tune(7e6, {});
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Dsp), "RTL-SDR, direct sampling, automatic gain, Bias-T");
	CloseAndWait(source);
}

TEST(RtlSdrSettingsStayWithinTheHardware)
{
	const auto limit = modules::LimitRtlSdrSettings;
	CHECK(limit({}) == RtlSdrSettings());
	CHECK((limit({.gain = 9999, .sampleRate = 1e9, .filterWidth = 1e9, .decimation = 100, .ppm = 1000}) ==
		RtlSdrSettings{.gain = 496, .sampleRate = 3.2e6, .filterWidth = 6e6, .decimation = 16, .ppm = 100}));
	CHECK((limit({.gain = -9999, .sampleRate = -1, .filterWidth = 0, .decimation = 0, .ppm = -1000}) ==
		RtlSdrSettings{.gain = 0, .sampleRate = 0.96e6, .filterWidth = 2.1e6, .decimation = 1, .ppm = -100}));
	CHECK((limit({.gain = 200, .sampleRate = 2e6, .filterWidth = 2.3e6, .decimation = 6}) ==
		RtlSdrSettings{.gain = 197, .sampleRate = 1.92e6, .filterWidth = 2.1e6, .decimation = 4}));
	for (const double rate : modules::kRtlSdrSampleRates)
	{
		CHECK_EQUAL(limit({.sampleRate = rate}).sampleRate, rate);
		CHECK(rate > 900e3 && rate <= 3.2e6); // The library refuses others
		CHECK_EQUAL(std::fmod(28.8e6, rate), 0.0);
	}
	CHECK(std::ranges::is_sorted(modules::kRtlSdrSampleRates));
	for (const int gain : modules::kRtlSdrGains)
		CHECK_EQUAL(limit({.gain = gain}).gain, gain);
	for (const double width : modules::kRtlSdrFilterWidths)
		CHECK_EQUAL(limit({.filterWidth = width}).filterWidth, width);
	CHECK_EQUAL(modules::RtlSdrFilterRequest(2.1e6), 1'700'000u);
	CHECK_EQUAL(modules::RtlSdrFilterRequest(2.8e6), 2'430'000u);
	CHECK_EQUAL(modules::RtlSdrFilterRequest(6e6), 6'000'000u);
}
