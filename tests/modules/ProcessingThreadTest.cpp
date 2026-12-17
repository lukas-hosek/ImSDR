// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/ProcessingThread.hpp"
#include "support/Test.hpp"
#include "support/TestProducer.hpp"

#include <format>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using dsp::RunEnd;
using modules::ProcessingThread;
using test::kBlockSamples;
using test::TestProducer;

constexpr auto kQueueDepth = 100ms;

// Writes down every call in short form
class RecordingProcessor final : public modules::IBlockProcessor
{
public:
	void ApplySettings() override { _calls += "settings "; }
	void StreamStarted(const dsp::StreamInfo& stream) override { _calls += std::format("start:{} ", stream.sampleRate); }
	void Process(const dsp::Block& block) override { _calls += std::format("block:{} ", block.Info().firstSample / 64); }
	void SamplesLost(uint64_t count) override { _calls += std::format("lost:{} ", count / 64); }

	void StreamEnded(dsp::RunEnd end) override { _calls += end == RunEnd::Stopped ? "stopped " : "restarting "; }

	// Only once the thread is closed
	std::string CallsWithoutSettings() const
	{
		std::string calls = _calls;
		for (size_t found = calls.find("settings "); found != std::string::npos; found = calls.find("settings "))
			calls.erase(found, std::string_view("settings ").size());
		return calls;
	}
	const std::string& Calls() const { return _calls; }

private:
	std::string _calls;
};

static void WaitUntilClosed(const ProcessingThread& thread)
{
	for (int i = 0; i < 5000 && !thread.IsClosed(); ++i)
		std::this_thread::sleep_for(1ms);
	CHECK(thread.IsClosed());
}

TEST(SettingsComeBeforeEverythingElse)
{
	TestProducer producer;
	RecordingProcessor processor;
	ProcessingThread thread(processor, "test");
	thread.SetInput(&producer.Stream(), kQueueDepth);
	producer.Begin();
	producer.Publish();
	producer.Publish();
	producer.Stream().EndRun(RunEnd::Stopped);
	thread.Close();
	WaitUntilClosed(thread);
	// Waking for the new input may have applied the settings once more at the start
	CHECK(processor.Calls().ends_with("settings start:64000 settings block:0 settings block:1 stopped ")
		|| processor.Calls().ends_with("settings start:64000 settings block:0 settings block:1 stopped settings "));
}

TEST(WakeAppliesSettingsWithoutAStream)
{
	RecordingProcessor processor;
	ProcessingThread thread(processor, "test");
	thread.Wake();
	std::this_thread::sleep_for(20ms);
	thread.Close();
	WaitUntilClosed(thread);
	CHECK(processor.Calls().starts_with("settings "));
	CHECK_EQUAL(processor.CallsWithoutSettings(), "");
}

// Keeps only the newest settings
class SettingsProcessor final : public modules::IBlockProcessor
{
public:
	void ApplySettings() override { appliedSettings = settings.load(); }
	void StreamStarted(const dsp::StreamInfo&) override {}
	void Process(const dsp::Block&) override {}
	void SamplesLost(uint64_t) override {}
	void StreamEnded(dsp::RunEnd) override {}

	std::atomic<int> settings = 0;
	std::atomic<int> appliedSettings = 0;
};

TEST(SettingsSurviveAChangeOfTheInput)
{
	TestProducer producer;
	SettingsProcessor processor;
	ProcessingThread thread(processor, "test");
	for (int round = 1; round <= 500; ++round)
	{
		processor.settings = round;
		thread.Wake();
		// Nothing else comes from a source that isn't running
		thread.SetInput(round % 2 == 0 ? nullptr : &producer.Stream(), kQueueDepth);
		for (int i = 0; i < 2000 && processor.appliedSettings != round; ++i)
			std::this_thread::sleep_for(100us);
		CHECK_EQUAL(processor.appliedSettings.load(), round);
	}
}

TEST(RestartKeepsTheOrder)
{
	TestProducer producer;
	RecordingProcessor processor;
	ProcessingThread thread(processor, "test");
	thread.SetInput(&producer.Stream(), kQueueDepth);
	producer.Begin();
	producer.Publish();
	producer.Stream().EndRun(RunEnd::Restarting);
	producer.Begin({.sampleRate = 32'000, .maxBlockSamples = kBlockSamples});
	producer.Publish();
	producer.Stream().EndRun(RunEnd::Restarting);
	producer.Stream().CancelRestart();
	producer.Release();
	thread.Close();
	WaitUntilClosed(thread);
	CHECK_EQUAL(processor.CallsWithoutSettings(),
		"start:64000 block:0 restarting start:32000 block:0 restarting stopped ");
	CHECK(producer.IsIdle());
}

TEST(CloseInTheMiddleOfARunFinishesTheQueue)
{
	TestProducer producer;
	RecordingProcessor processor;
	ProcessingThread thread(processor, "test");
	thread.SetInput(&producer.Stream(), kQueueDepth);
	producer.Begin();
	for (int i = 0; i < 5; ++i)
		producer.Publish();
	thread.Close();
	producer.Publish();
	WaitUntilClosed(thread);
	CHECK_EQUAL(processor.CallsWithoutSettings(), "start:64000 block:0 block:1 block:2 block:3 block:4 stopped ");
}

TEST(NewInputFinishesTheOldOne)
{
	TestProducer first;
	TestProducer second;
	RecordingProcessor processor;
	ProcessingThread thread(processor, "test");
	first.Begin();
	first.Publish(); // before the module joins
	second.Begin({.sampleRate = 32'000, .maxBlockSamples = kBlockSamples});

	thread.SetInput(&first.Stream(), kQueueDepth);
	first.Publish();
	thread.SetInput(&second.Stream(), kQueueDepth);
	first.Publish();
	second.Publish();
	thread.SetInput(nullptr, kQueueDepth);
	second.Publish();
	thread.Close();
	WaitUntilClosed(thread);
	CHECK_EQUAL(processor.CallsWithoutSettings(), "start:64000 block:1 stopped start:32000 block:0 stopped ");
}

TEST(GapsAreReportedWithTheirLength)
{
	TestProducer producer;
	RecordingProcessor processor;
	ProcessingThread thread(processor, "test");
	thread.SetInput(&producer.Stream(), kQueueDepth);
	producer.Begin();
	producer.Publish();
	producer.Skip(3 * kBlockSamples);
	producer.Publish();
	producer.Publish();
	thread.Close();
	WaitUntilClosed(thread);
	CHECK_EQUAL(processor.CallsWithoutSettings(), "start:64000 block:0 lost:3 block:4 block:5 stopped ");
}

TEST(DestructorWaitsForTheQueue)
{
	TestProducer producer;
	RecordingProcessor processor;
	{
		ProcessingThread thread(processor, "test");
		thread.SetInput(&producer.Stream(), kQueueDepth);
		producer.Begin();
		producer.Publish();
	}
	CHECK_EQUAL(processor.CallsWithoutSettings(), "start:64000 block:0 stopped ");
	producer.Stream().EndRun(RunEnd::Stopped);
	producer.Release();
	CHECK(producer.IsIdle());
}

TEST(InputChangesAtAnyMoment)
{
	TestProducer producer;
	RecordingProcessor processor;
	std::atomic<bool> isDone = false;
	{
		ProcessingThread thread(processor, "test");
		producer.Begin();
		std::jthread producerThread([&producer, &isDone]
		{
			while (!isDone)
				producer.Publish();
			producer.Stream().EndRun(RunEnd::Stopped);
		});
		for (int i = 0; i < 300; ++i)
			thread.SetInput(i % 3 == 2 ? nullptr : &producer.Stream(), kQueueDepth);
		isDone = true;
	}
	producer.Release();
	CHECK(producer.IsIdle());

	// Every start has its end
	const std::string calls = processor.CallsWithoutSettings();
	size_t startCount = 0;
	size_t endCount = 0;
	for (size_t i = calls.find("start:"); i != std::string::npos; i = calls.find("start:", i + 1))
		++startCount;
	for (size_t i = calls.find("stopped"); i != std::string::npos; i = calls.find("stopped", i + 1))
		++endCount;
	CHECK_EQUAL(startCount, 200u);
	CHECK_EQUAL(endCount, 200u);
}
