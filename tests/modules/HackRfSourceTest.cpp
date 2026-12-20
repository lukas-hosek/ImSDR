// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfSource.hpp"
#include "support/FakeHackRf.hpp"
#include "support/StreamCollector.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <algorithm>
#include <functional>
#include <random>

using namespace std::chrono_literals;
using dsp::RunEnd;
using modules::HackRfControl;
using modules::HackRfSettings;
using modules::HackRfSource;
using modules::IqStreamKind;
using modules::SourceState;
using test::HackRfDesk;
using test::StreamCollector;

static const std::string kSerial = "0000000000000000457863dc2b5a";
static const std::vector<std::string> kAllSettings = {"rate 8000000.0", "filter 6000000", "frequency 100000000",
	"lna 24", "vga 30", "preamp off", "bias-t off"};

static void UpdateUntil(HackRfSource& source, const std::function<bool()>& isDone)
{
	CHECK(test::UpdateUntil(source, isDone));
}

static void UpdateUntil(HackRfSource& source, SourceState state)
{
	UpdateUntil(source, [&source, state] { return source.GetStatus().state == state; });
}

static void CloseAndWait(HackRfSource& source)
{
	source.Close();
	UpdateUntil(source, [&source] { return source.IsClosed(); });
}

// A HackRF that is plugged in, and the thread that works with it
struct HackRfTester
{
	// Until the source has looked at its device, so that this doesn't get into the calls of a test
	void Settle(HackRfSource& source)
	{
		UpdateUntil(source, [&source] { return !source.Report().firmware.IsEmpty(); });
		desk.TakeCalls();
	}

	HackRfDesk desk{{kSerial}};
	HackRfControl control{std::make_unique<test::FakeHackRfLibrary>(desk), 20ms};
};

static std::vector<std::string> Joined(std::vector<std::string> first, const std::vector<std::string>& last)
{
	first.insert(first.end(), last.begin(), last.end());
	return first;
}

TEST(HackRfProviderListsItsDevices)
{
	HackRfDesk desk({kSerial, "1"});
	modules::HackRfProvider provider(std::make_unique<test::FakeHackRfLibrary>(desk));
	const std::vector<modules::SourceDevice> devices = provider.Devices();
	CHECK_EQUAL(devices.size(), 2u);
	CHECK_EQUAL(devices[0].id, kSerial);
	CHECK_EQUAL(devices[0].label, "HackRF One · 2b5a");
	CHECK_EQUAL(devices[1].label, "HackRF One · 1");
	test::TestContext app;
	const std::unique_ptr<modules::IIqSource> source = provider.Create(app.context, kSerial);
	CHECK_EQUAL(source->TypeId(), "hackrf");
	CHECK(source->GetStatus().state == SourceState::Stopped);
}

TEST(HackRfReceives)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	CHECK(source.GetStatus().state == SourceState::Stopped);
	tester.Settle(source);
	CHECK_EQUAL(source.GetStatus().device.View(), "HackRF One · fw 2026.01.1");
	// Other programs can use it as long as it isn't started
	CHECK_EQUAL(tester.desk.openCount, 0);

	StreamCollector record(source.RecordStream());
	source.Start();
	CHECK(source.GetStatus().state == SourceState::Starting);
	UpdateUntil(source, SourceState::Running);
	CHECK(tester.desk.TakeCalls() == Joined(Joined({"open " + kSerial}, kAllSettings), {"start"}));
	UpdateUntil(source, [&record] { return record.Runs().size() == 1 && record.Runs()[0].blocks.size() >= 20; });
	source.Stop();
	CHECK(source.GetStatus().state == SourceState::Stopping);
	UpdateUntil(source, SourceState::Stopped);
	CHECK(source.GetStatus().error.IsEmpty());
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"stop"}));
	CHECK_EQUAL(tester.desk.openCount, 0);
	CloseAndWait(source);
	record.Close();

	const StreamCollector::Run run = record.Runs()[0];
	CHECK(run.stream.format == dsp::SampleFormat::Ci8);
	CHECK_EQUAL(run.stream.sampleRate, 8e6);
	CHECK_EQUAL(run.lostSamples, 0u);
	CHECK(run.ends == std::vector<RunEnd>({RunEnd::Stopped}));
	constexpr size_t kBlockSamples = test::FakeHackRfDevice::kTransferSamples;
	// The device always loses samples in the first one
	const size_t firstTransfer = static_cast<size_t>(run.bytes[0]);
	CHECK(firstTransfer > 0);
	const std::vector<std::chrono::system_clock::time_point> sendTimes = tester.desk.SendTimes();
	const std::chrono::duration<double> blockDuration(kBlockSamples / 8e6);
	for (size_t i = 0; i < run.blocks.size(); ++i)
	{
		const dsp::BlockInfo& info = run.blocks[i];
		// The time of its first sample, but it arrives after the last one
		CHECK(info.time + blockDuration <= sendTimes[firstTransfer + i]);
		CHECK(info.time + blockDuration + 1s > sendTimes[firstTransfer + i]);
		CHECK_EQUAL(info.firstSample, i * kBlockSamples);
		CHECK_EQUAL(info.centerFrequency, 100e6);
		CHECK(!info.retuned && !info.readjusted && !info.samplesLost && !info.jumped);
		CHECK(!info.mirrored && !info.dcBlocked);
		CHECK_EQUAL(static_cast<uint8_t>(run.bytes[i * kBlockSamples * 2]), static_cast<uint8_t>(firstTransfer + i));
	}
}

TEST(HackRfMarksTheFirstBlockAfterTuning)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	StreamCollector record(source.RecordStream());
	const dsp::Converter converter = {.mixing = dsp::Converter::Mixing::LoMinusSdr, .loFrequency = 10e9};
	const dsp::Converter otherLo = {.mixing = dsp::Converter::Mixing::LoMinusSdr, .loFrequency = 11e9};
	source.Tune(200e6, {});
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() > 5000; });
	source.Tune(300e6, {});
	CHECK_EQUAL(source.CenterFrequency(), 300e6);
	UpdateUntil(source, [&record] { return record.Runs()[0].blocks.back().centerFrequency == 300e6; });
	source.Tune(300e6, converter);
	CHECK_EQUAL(source.CenterFrequency(), 9.7e9);
	UpdateUntil(source, [&record] { return record.Runs()[0].blocks.back().centerFrequency == 9.7e9; });
	source.Tune(300e6, otherLo);
	CHECK_EQUAL(source.CenterFrequency(), 10.7e9);
	UpdateUntil(source, [&record] { return record.Runs()[0].blocks.back().centerFrequency == 10.7e9; });
	CloseAndWait(source);
	record.Close();

	std::vector<double> frequencies;
	const StreamCollector::Run run = record.Runs()[0];
	for (size_t i = 0; i < run.blocks.size(); ++i)
	{
		const dsp::BlockInfo& info = run.blocks[i];
		// Samples from the old frequency must not look as if they came from the new one. The other way round can't be
		// avoided for the block during which the device was tuned.
		const std::byte received = run.bytes[(i + 1) * test::FakeHackRfDevice::kTransferSamples * 2 - 1];
		CHECK(received == std::byte(3) || (info.centerFrequency == 200e6 && received == std::byte(2)));
		const bool isNew = frequencies.empty() || info.centerFrequency != frequencies.back();
		// Another LO only changes what the frequencies are called
		CHECK_EQUAL(info.retuned, isNew && !frequencies.empty() && info.centerFrequency != 10.7e9);
		CHECK_EQUAL(info.mirrored, info.centerFrequency > 9e9);
		CHECK(info.converter == (info.centerFrequency > 10e9 ? otherLo : info.mirrored ? converter : dsp::Converter()));
		if (isNew)
			frequencies.push_back(info.centerFrequency);
	}
	CHECK(frequencies == std::vector<double>({200e6, 300e6, 9.7e9, 10.7e9}));
	// Another converter doesn't touch the device
	int tunedCount = 0;
	for (const std::string& call : tester.desk.TakeCalls())
		tunedCount += call.starts_with("frequency") ? 1 : 0;
	CHECK_EQUAL(tunedCount, 2);
}

// The balancer has to measure again then
TEST(HackRfMarksTheFirstBlockAfterAnotherGainOrFilter)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	StreamCollector record(source.RecordStream());
	source.Start();
	const auto countMarked = [&record] { return std::ranges::count_if(record.Runs()[0].blocks,
		[](const dsp::BlockInfo& info) { return info.readjusted; }); };
	const auto receiveMore = [&]
	{
		const uint64_t enough = record.TotalSamples() + 10 * test::FakeHackRfDevice::kTransferSamples;
		UpdateUntil(source, [&record, enough] { return record.TotalSamples() >= enough; });
	};
	receiveMore();
	const std::vector<std::function<void(HackRfSettings&)>> adjustments = {
		[](HackRfSettings& settings) { settings.lnaGain = 8; },
		[](HackRfSettings& settings) { settings.vgaGain = 20; },
		[](HackRfSettings& settings) { settings.preamp = true; },
		[](HackRfSettings& settings) { settings.filterWidth = 5e6; },
	};
	int markedCount = 0;
	for (const std::function<void(HackRfSettings&)>& adjust : adjustments)
	{
		HackRfSettings settings = source.Settings();
		adjust(settings);
		source.SetSettings(settings);
		++markedCount;
		UpdateUntil(source, [&] { return countMarked() == markedCount; });
	}
	HackRfSettings settings = source.Settings();
	settings.biasTee = true;
	settings.corrections.iqBalancer = true;
	source.SetSettings(settings);
	source.Tune(300e6, {});
	receiveMore();
	CHECK_EQUAL(countMarked(), markedCount);
	CloseAndWait(source);
	record.Close();
}

TEST(HackRfChangesOnlyWhatIsNew)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	tester.Settle(source);
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.TakeCalls();

	const auto change = [&](const std::function<void(HackRfSettings&)>& edit, const std::vector<std::string>& calls)
	{
		HackRfSettings settings = source.Settings();
		edit(settings);
		source.SetSettings(settings);
		std::vector<std::string> made;
		UpdateUntil(source, [&]
		{
			made = Joined(std::move(made), tester.desk.TakeCalls());
			return made.size() >= calls.size();
		});
		CHECK(made == calls);
	};
	change([](HackRfSettings& settings) { settings.lnaGain = 32; }, {"lna 32"});
	change([](HackRfSettings& settings) { settings.vgaGain = 12; }, {"vga 12"});
	change([](HackRfSettings& settings) { settings.preamp = true; }, {"preamp on"});
	change([](HackRfSettings& settings) { settings.biasTee = true; }, {"bias-t on"});
	change([](HackRfSettings& settings) { settings.filterWidth = 5e6; }, {"filter 5000000"});
	// Setting the rate changes the filter as well
	change([](HackRfSettings& settings) { settings.ppm = 10; },
		{"rate 7999920.0", "filter 5000000", "frequency 99999000"});
	change([](HackRfSettings& settings) { settings.corrections = {.iqBalancer = true}; }, {});
	CHECK_EQUAL(source.SampleRate(), 8e6);

	UpdateUntil(source, [&record] { return record.TotalSamples() > 0; });
	CloseAndWait(source);
	record.Close();
	CHECK_EQUAL(record.Runs().size(), 1u);
	CHECK_EQUAL(record.Runs()[0].lostSamples, 0u);
}

TEST(HackRfRestartsForAnotherRate)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	tester.Settle(source);
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() > 0; });
	tester.desk.TakeCalls();

	HackRfSettings settings = source.Settings();
	settings.sampleRate = 20e6;
	source.SetSettings(settings);
	CHECK(source.GetStatus().state == SourceState::Running);
	UpdateUntil(source, [&record] { return record.Runs().size() == 2 && !record.Runs()[1].blocks.empty(); });
	// The device stays open
	std::vector<std::string> calls = kAllSettings;
	calls[0] = "rate 20000000.0";
	calls[1] = "filter 15000000";
	CHECK(tester.desk.TakeCalls() == Joined(Joined({"stop"}, calls), {"start"}));

	settings.decimation = 4;
	source.SetSettings(settings);
	UpdateUntil(source, [&record] { return record.Runs().size() == 3 && !record.Runs()[2].blocks.empty(); });
	CHECK_EQUAL(source.SampleRate(), 5e6);
	CloseAndWait(source);
	record.Close();

	const std::vector<StreamCollector::Run> runs = record.Runs();
	CHECK(runs[0].ends == std::vector<RunEnd>({RunEnd::Restarting}));
	CHECK_EQUAL(runs[1].stream.sampleRate, 20e6);
	CHECK(runs[1].ends == std::vector<RunEnd>({RunEnd::Restarting}));
	CHECK_EQUAL(runs[2].stream.sampleRate, 5e6);
	CHECK(runs[2].stream.format == dsp::SampleFormat::Cf32);
	CHECK(runs[2].ends == std::vector<RunEnd>({RunEnd::Stopped}));
	CHECK_EQUAL(runs[1].blocks[0].firstSample, 0u);
}

TEST(HackRfStopDuringARestartIsFinal)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	for (const auto delay : {0us, 100us, 500us, 2000us})
	{
		StreamCollector record(source.RecordStream());
		source.Start();
		UpdateUntil(source, [&record] { return record.TotalSamples() > 0; });
		HackRfSettings settings = source.Settings();
		settings.sampleRate = settings.sampleRate == 8e6 ? 10e6 : 8e6;
		source.SetSettings(settings);
		std::this_thread::sleep_for(delay);
		source.Stop();
		CHECK(source.GetStatus().state == SourceState::Stopping);
		UpdateUntil(source, SourceState::Stopped);
		UpdateUntil(source, [&tester] { return tester.desk.openCount == 0; });
		record.Close();
		CHECK_EQUAL(record.Runs().size(), 1u);
		CHECK(record.Runs()[0].ends.back() == RunEnd::Stopped);
	}
	CloseAndWait(source);
}

// The end of the old run has already promised the consumers another one
TEST(HackRfStopAfterTheOldRunHasEndedIsFinal)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() > 0; });
	source.SetSettings({.sampleRate = 10e6});
	while (record.Runs()[0].ends.empty())
		std::this_thread::sleep_for(1ms);
	source.Stop();
	// Leaving the stream would end it for the consumer as well, so it stays until it has seen the end
	UpdateUntil(source, [&record] { return record.Runs()[0].ends.back() == RunEnd::Stopped; });
	CHECK(source.GetStatus().state == SourceState::Stopped);
	CloseAndWait(source);
	record.Close();
	CHECK_EQUAL(record.Runs().size(), 1u);
	CHECK(record.Runs()[0].ends == std::vector<RunEnd>({RunEnd::Restarting, RunEnd::Stopped}));
}

TEST(HackRfCallThatFailsEndsTheRun)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	tester.Settle(source);
	for (const std::string call : {"open", "rate", "filter", "frequency", "lna", "vga", "preamp", "bias-t", "start"})
	{
		StreamCollector record(source.RecordStream());
		tester.desk.FailAt(call);
		source.Start();
		UpdateUntil(source, SourceState::Stopped);
		CHECK_EQUAL(source.GetStatus().error.View(), call + " failed");
		CHECK_EQUAL(tester.desk.openCount, 0);

		tester.desk.FailAt("");
		source.Start();
		UpdateUntil(source, SourceState::Running);
		CHECK(source.GetStatus().error.IsEmpty());

		// And while it receives
		if (call == "lna" || call == "frequency")
		{
			tester.desk.FailAt(call);
			source.Tune(source.CenterFrequency() + 1e6, {});
			HackRfSettings settings = source.Settings();
			settings.lnaGain = settings.lnaGain == 8 ? 16 : 8;
			source.SetSettings(settings);
			UpdateUntil(source, SourceState::Stopped);
			CHECK_EQUAL(source.GetStatus().error.View(), call + " failed");
			tester.desk.FailAt("");
		}
		source.Stop();
		UpdateUntil(source, SourceState::Stopped);
		record.Close();
		const std::vector<StreamCollector::Run> runs = record.Runs();
		for (const StreamCollector::Run& run : runs)
			CHECK(run.ends == std::vector<RunEnd>({RunEnd::Stopped}));
	}
	CloseAndWait(source);
}

TEST(HackRfIsUnpluggedAndComesBack)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() > 0; });
	tester.desk.Unplug(kSerial);
	std::vector<SourceState> states;
	UpdateUntil(source, [&]
	{
		if (states.empty() || states.back() != source.GetStatus().state)
			states.push_back(source.GetStatus().state);
		return states.back() == SourceState::Unavailable;
	});
	// It never looks as if it could be started again
	CHECK(states == std::vector<SourceState>({SourceState::Running, SourceState::Unavailable}));
	CHECK_EQUAL(source.GetStatus().error.View(), "The HackRF isn't connected");
	source.Start();
	CHECK(source.GetStatus().state == SourceState::Unavailable);

	// It doesn't go on by itself
	tester.desk.Plug(kSerial);
	UpdateUntil(source, SourceState::Stopped);
	for (int i = 0; i < 50; ++i)
	{
		source.Update();
		std::this_thread::sleep_for(1ms);
	}
	CHECK(source.GetStatus().state == SourceState::Stopped);
	source.Start();
	UpdateUntil(source, [&record] { return record.Runs().size() == 2 && !record.Runs()[1].blocks.empty(); });
	CloseAndWait(source);
	record.Close();
	CHECK(record.Runs()[0].ends == std::vector<RunEnd>({RunEnd::Stopped}));
}

// The list of devices is old when the samples stop coming
TEST(HackRfNoticesAtOnceThatItWasUnplugged)
{
	HackRfDesk desk({kSerial});
	HackRfControl control(std::make_unique<test::FakeHackRfLibrary>(desk), 1h);
	HackRfSource source(control, kSerial);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	desk.Unplug(kSerial);
	UpdateUntil(source, [&source] { return source.GetStatus().state != SourceState::Running; });
	CHECK(source.GetStatus().state == SourceState::Unavailable);
	CHECK_EQUAL(source.Report().error.View(), "The HackRF was unplugged");
	CloseAndWait(source);
}

TEST(HackRfThatStopsByItselfSaysSo)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.hasStalled = true;
	UpdateUntil(source, SourceState::Stopped);
	CHECK_EQUAL(source.GetStatus().error.View(), "The HackRF has stopped sending samples");
	tester.desk.hasStalled = false;
	source.Start();
	UpdateUntil(source, SourceState::Running);
	CHECK(source.GetStatus().error.IsEmpty());
	CloseAndWait(source);
}

TEST(HackRfCountsWhatTheHardwareLost)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	StreamCollector record(source.RecordStream());
	// Those at the beginning aren't counted
	tester.desk.SetLosses({.gapCount = 2, .longestGapBytes = 13'000});
	source.Start();
	UpdateUntil(source, SourceState::Running);
	CHECK_EQUAL(source.GetStatus().hardwareGaps, 0u);
	tester.desk.SetLosses({.gapCount = 5, .longestGapBytes = 1'600'000});
	UpdateUntil(source, [&source] { return source.GetStatus().hardwareGaps == 3; });
	CHECK_NEAR(source.GetStatus().longestHardwareGap, 0.1, 1e-9);
	CHECK(source.Report().hasExternalClock);
	// Asking again doesn't find new ones
	const int readCount = tester.desk.lossesReadCount;
	UpdateUntil(source, [&] { return tester.desk.lossesReadCount > readCount; });
	const uint64_t samplesBefore = record.TotalSamples();
	UpdateUntil(source, [&] { return record.TotalSamples() > samplesBefore + 20'000; });
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	// It stays visible until the next start
	CHECK_EQUAL(source.GetStatus().hardwareGaps, 3u);
	tester.desk.SetLosses({});
	source.Start();
	UpdateUntil(source, SourceState::Running);
	CHECK_EQUAL(source.GetStatus().hardwareGaps, 0u);
	CloseAndWait(source);
	record.Close();

	int markedCount = 0;
	const StreamCollector::Run run = record.Runs()[0];
	for (const dsp::BlockInfo& info : run.blocks)
		markedCount += info.samplesLost ? 1 : 0;
	CHECK_EQUAL(markedCount, 1);
}

TEST(LockedHackRfKeepsItsStream)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	source.Tune(200e6, {});
	const HackRfSettings before = source.Settings();
	source.SetLock("Baseband");
	source.SetSettings({.lnaGain = 8, .vgaGain = 2, .preamp = true, .biasTee = true,
		.corrections = {.iqBalancer = true}, .sampleRate = 2e6, .filterWidth = 5e6, .decimation = 2, .ppm = 1});
	source.Tune(300e6, {});
	HackRfSettings expected = before;
	expected.lnaGain = 8;
	expected.vgaGain = 2;
	expected.preamp = true;
	expected.biasTee = true;
	expected.corrections = {.iqBalancer = true};
	CHECK(source.Settings() == expected);
	CHECK_EQUAL(source.CenterFrequency(), 200e6);
	CHECK_EQUAL(source.GetTunableRange().lowest, 196e6);
	CHECK_EQUAL(source.GetTunableRange().highest, 204e6);

	source.SetLock("");
	CHECK_EQUAL(source.GetTunableRange().lowest, -3e6);
	CHECK_EQUAL(source.GetTunableRange().highest, 6004e6);
	source.Tune(300e6, {.mixing = dsp::Converter::Mixing::LoMinusSdr, .loFrequency = 10e9});
	CHECK_EQUAL(source.GetTunableRange().lowest, 3996e6);
	CHECK_EQUAL(source.GetTunableRange().highest, 10'003e6);
	CloseAndWait(source);
}

TEST(HackRfShowsWhatItsConverterGets)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	source.Tune(3.2e9, {});
	tester.Settle(source);
	CHECK(source.Report().hasExternalClock);
	CHECK_EQUAL(source.AdcLevel().power, 0.0f);
	source.Start();
	// All samples are 32 + 32j of 128, except the first ones of the transfers, which count from 0
	UpdateUntil(source, [&source] { return source.AdcLevel().peak > 100 / 128.0f; });
	CHECK_NEAR(source.AdcLevel().power, 0.125, 0.001);
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	CHECK_EQUAL(source.AdcLevel().power, 0.0f);
	CHECK_EQUAL(source.AdcLevel().peak, 0.0f);
	CloseAndWait(source);
}

TEST(HackRfSettingsStayWithinTheHardware)
{
	const HackRfSettings wild = {.lnaGain = 39, .vgaGain = -5, .sampleRate = 11e6, .filterWidth = 5.2e6,
		.decimation = 7, .ppm = 1000};
	const HackRfSettings limited = modules::LimitHackRfSettings(wild);
	CHECK_EQUAL(limited.lnaGain, 32);
	CHECK_EQUAL(limited.vgaGain, 0);
	CHECK_EQUAL(limited.sampleRate, 10e6);
	CHECK_EQUAL(limited.filterWidth, 5e6);
	CHECK_EQUAL(limited.decimation, 4);
	CHECK_EQUAL(limited.ppm, 100.0);
	CHECK(modules::LimitHackRfSettings(HackRfSettings()) == HackRfSettings());

	CHECK_EQUAL(modules::HackRfFilterWidth({.sampleRate = 2e6}), 1.75e6);
	CHECK_EQUAL(modules::HackRfFilterWidth({.sampleRate = 4e6}), 2.5e6);
	CHECK_EQUAL(modules::HackRfFilterWidth({.sampleRate = 20e6}), 15e6);
	CHECK_EQUAL(modules::HackRfFilterWidth({.sampleRate = 2e6, .filterWidth = 28e6}), 28e6);
	CHECK_EQUAL(modules::HackRfFilterWidth({.sampleRate = 2e6, .filterWidth = 1}), 1.75e6);
}

TEST(HackRfStateSurvivesSaving)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	source.SetSettings({.lnaGain = 8, .vgaGain = 2, .preamp = true, .corrections = {.iqBalancer = true},
		.sampleRate = 2e6, .filterWidth = 5e6, .decimation = 2, .ppm = 1.5});
	HackRfSource copy(tester.control, kSerial);
	CHECK(copy.LoadState(source.SaveState(), modules::StateUse::Session).has_value());
	CHECK(copy.Settings() == source.Settings());
	CHECK(!copy.LoadState("{", modules::StateUse::Session).has_value());
	CHECK(copy.Settings() == source.Settings());
	CHECK_EQUAL(copy.DescribeHardware(IqStreamKind::Record), "HackRF One, LNA 8 dB, VGA 2 dB, Preamp, IQ balancer");
	// From before there was a balancer. The DC block had another place then, so it is on again.
	CHECK(copy.LoadState(R"({"lnaGain": 16, "dcBlock": false})", modules::StateUse::Session).has_value());
	CHECK((copy.Settings() == HackRfSettings{.lnaGain = 16}));
	CHECK((copy.Settings().corrections == modules::IqCorrections{.dcBlock = true}));
	CloseAndWait(source);
	CloseAndWait(copy);
}

// It may put its voltage on an antenna that shorts DC
TEST(HackRfNeverRestoresTheBiasTee)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	source.SetSettings({.lnaGain = 8, .biasTee = true});
	const std::string state = source.SaveState();
	CHECK(!state.contains("\"biasTee\":true"));
	HackRfSource copy(tester.control, kSerial);
	CHECK(copy.LoadState(state, modules::StateUse::Session).has_value());
	CHECK((copy.Settings() == HackRfSettings{.lnaGain = 8}));
	// Also when the JSON says it is on, as an older version or the user may have written it
	CHECK(copy.LoadState(R"({"lnaGain": 16, "biasTee": true})", modules::StateUse::Session).has_value());
	CHECK((copy.Settings() == HackRfSettings{.lnaGain = 16}));
	CloseAndWait(source);
	tester.Settle(copy);

	copy.Start();
	UpdateUntil(copy, SourceState::Running);
	const std::vector<std::string> calls = tester.desk.TakeCalls();
	CHECK(std::ranges::contains(calls, "bias-t off"));
	CHECK(!std::ranges::contains(calls, "bias-t on"));
	CloseAndWait(copy);
}

// For the window of the recorder and the metadata of its files
TEST(HackRfDescribesWhatIsRecorded)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	source.SetSettings({.lnaGain = 8, .vgaGain = 2, .sampleRate = 8e6, .decimation = 1});
	dsp::StreamInfo stream = source.RecordStreamInfo();
	CHECK(stream.format == dsp::SampleFormat::Ci8);
	CHECK_EQUAL(stream.sampleRate, 8e6);
	CHECK_EQUAL(stream.decimation, 1);
	// The corrections don't touch the samples as received
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Record), "HackRF One, LNA 8 dB, VGA 2 dB");
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Dsp), "HackRF One, LNA 8 dB, VGA 2 dB, DC block");
	source.SetSettings({.lnaGain = 8, .vgaGain = 2, .corrections = {.dcBlock = true, .iqBalancer = true}});
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Record), "HackRF One, LNA 8 dB, VGA 2 dB");
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Dsp), "HackRF One, LNA 8 dB, VGA 2 dB, DC block, IQ balancer");

	source.SetSettings({.lnaGain = 8, .vgaGain = 2, .sampleRate = 8e6, .decimation = 4});
	source.Tune(739.55e6, {dsp::Converter::Mixing::SdrPlusLo, 9750e6});
	stream = source.RecordStreamInfo();
	CHECK(stream.format == dsp::SampleFormat::Cf32);
	CHECK_EQUAL(stream.sampleRate, 2e6);
	CHECK_EQUAL(stream.decimation, 4);
	CHECK_NEAR(stream.effectiveBits, 9, 1e-6);
	for (const IqStreamKind kind : {IqStreamKind::Record, IqStreamKind::Dsp})
		CHECK_EQUAL(source.DescribeHardware(kind),
			"HackRF One, LNA 8 dB, VGA 2 dB, DC block; RF = SDR + 9750 MHz");
	CloseAndWait(source);
}

// Such as a recorder whose REC key is pressed right after Stop or a change of the rate
TEST(HackRfDoesNotGiveTheRestOfARunToThoseThatComeLate)
{
	HackRfTester tester;
	HackRfSource source(tester.control, kSerial);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.areCallsHeld = true;
	source.SetSettings({.sampleRate = 4e6});
	StreamCollector afterChange(source.RecordStream());
	tester.desk.areCallsHeld = false;
	UpdateUntil(source, [&] { return !afterChange.Runs().empty(); });
	tester.desk.areCallsHeld = true;
	source.Stop();
	StreamCollector afterStop(source.RecordStream());
	tester.desk.areCallsHeld = false;
	UpdateUntil(source, SourceState::Stopped);
	source.Start();
	UpdateUntil(source, [&] { return !afterStop.Runs().empty(); });
	CloseAndWait(source);
	afterChange.Close();
	afterStop.Close();
	CHECK_EQUAL(afterChange.Runs().size(), 2u);
	CHECK_EQUAL(afterChange.Runs()[0].stream.sampleRate, 4e6);
	CHECK_EQUAL(afterStop.Runs().size(), 1u);
}

// The same device is selected again before its last source has closed it
TEST(HackRfSourcesTakeTurns)
{
	HackRfTester tester;
	for (int round = 0; round < 20; ++round)
	{
		HackRfSource first(tester.control, kSerial);
		first.Start();
		UpdateUntil(first, SourceState::Running);
		HackRfSource second(tester.control, kSerial);
		first.Close();
		second.Start();
		UpdateUntil(second, [&]
		{
			first.Update();
			return second.GetStatus().state != SourceState::Starting;
		});
		CHECK(second.GetStatus().state == SourceState::Running);
		CloseAndWait(second);
		UpdateUntil(first, [&first] { return first.IsClosed(); });
	}
	CHECK_EQUAL(tester.desk.openCount, 0);
}

// The control thread is in the middle of its work for the first source, so it hears of both changes at once
TEST(HackRfWaitsUntilItsLastSourceHasClosedIt)
{
	HackRfTester tester;
	HackRfSource first(tester.control, kSerial);
	first.Start();
	UpdateUntil(first, SourceState::Running);
	HackRfSource second(tester.control, kSerial);

	tester.desk.areCallsHeld = true;
	first.Tune(200e6, {});
	UpdateUntil(first, [&tester] { return tester.desk.isInCall.load(); });
	first.Close();
	second.Start();
	tester.desk.areCallsHeld = false;
	UpdateUntil(second, [&]
	{
		first.Update();
		return second.GetStatus().state != SourceState::Starting;
	});
	CHECK(second.GetStatus().state == SourceState::Running);
	CloseAndWait(second);
	UpdateUntil(first, [&first] { return first.IsClosed(); });
}

TEST(HackRfMayBeDestroyedWhileItReceives)
{
	HackRfTester tester;
	{
		HackRfSource source(tester.control, kSerial);
		source.Start();
		UpdateUntil(source, SourceState::Running);
	}
	CHECK_EQUAL(tester.desk.openCount, 0);
	{
		HackRfSource source(tester.control, kSerial);
		source.Start();
	}
	CHECK_EQUAL(tester.desk.openCount, 0);
}

// Everything a user can do, at any moment
TEST(HackRfSurvivesQuickChanges)
{
	HackRfTester tester;
	std::mt19937 random(1);
	for (int round = 0; round < 20; ++round)
	{
		if (!tester.desk.IsPlugged(kSerial))
			tester.desk.Plug(kSerial);
		tester.desk.FailAt("");
		HackRfSource source(tester.control, kSerial);
		StreamCollector dsp(source.DspStream());
		StreamCollector record(source.RecordStream());
		for (int step = 0; step < 60; ++step)
		{
			HackRfSettings settings = source.Settings();
			switch (random() % 10)
			{
			case 0:
			case 1:
			case 2:
				source.Start();
				break;
			case 3:
				source.Stop();
				break;
			case 4:
				settings.sampleRate = modules::kHackRfSampleRates[random() % modules::kHackRfSampleRates.size()];
				source.SetSettings(settings);
				break;
			case 5:
				settings.decimation = 1 << random() % 3;
				settings.lnaGain = static_cast<int>(random() % 40);
				source.SetSettings(settings);
				break;
			case 6:
				source.Tune(static_cast<double>(random() % 1000) * 1e6, {});
				break;
			case 7:
				if (tester.desk.IsPlugged(kSerial))
					tester.desk.Unplug(kSerial);
				else
					tester.desk.Plug(kSerial);
				break;
			case 8:
				tester.desk.FailAt(random() % 2 == 0 ? "lna" : "");
				break;
			case 9:
				std::this_thread::sleep_for(std::chrono::microseconds(random() % 10'000));
				break;
			}
			source.Update();
		}
		CloseAndWait(source);
		CHECK_EQUAL(tester.desk.openCount, 0);
		dsp.Close();
		record.Close();
		for (const StreamCollector* const stream : {&dsp, &record})
		{
			const std::vector<StreamCollector::Run> runs = stream->Runs();
			for (const StreamCollector::Run& run : runs)
			{
				CHECK(!run.ends.empty());
				CHECK_EQUAL(run.lostSamples, 0u);
			}
			if (!runs.empty())
				CHECK(runs.back().ends.back() == RunEnd::Stopped);
		}
	}
}
