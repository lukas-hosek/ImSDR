// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/Thread.hpp"
#include "dsp/BlockPool.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptModule.hpp"
#include "support/AhrptSignal.hpp"
#include "support/AllocationCounter.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/MacroPattern.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <thread>
#include <vector>

using modules::MetopAhrptDecoder;
using modules::MetopAhrptModule;
using modules::MetopAhrptProcessor;
using modules::MetopAhrptStatus;
using test::AhrptSignal;
using RecordingState = modules::RecordingStatus::State;
using namespace std::chrono_literals;

using AhrptSamples = std::vector<std::complex<float>>;

constexpr double kAhrptRate = 5e6;
constexpr int kAhrptBlockSamples = 50'000; // 10 ms
constexpr double kAhrptSdrFrequency = 1'701e6;
constexpr double kAhrptFrequency = 1'701.3e6;
constexpr auto kAhrptTime = std::chrono::sys_days(std::chrono::May / 14 / 2026) + 8h + 30min;

static AhrptSamples MakeAhrptNoise(double frames)
{
	// A signal that is far too weak is nothing but noise
	return AhrptSignal(static_cast<size_t>(frames), 99).Samples(kAhrptRate, -30);
}

static AhrptSamples MakeAhrptSamples(const AhrptSignal& signal)
{
	return signal.Samples(kAhrptRate, 9, kAhrptFrequency - kAhrptSdrFrequency);
}

// An SDR that receives what the test gives it
struct AhrptSource
{
	dsp::StreamInfo Info() const { return {.sampleRate = kAhrptRate, .maxBlockSamples = kAhrptBlockSamples}; }

	base::Ref<dsp::Block> MakeBlock(std::span<const std::complex<float>> samples)
	{
		base::Ref<dsp::Block> block = pool.TryAcquire();
		while (!block)
		{
			std::this_thread::sleep_for(1ms);
			block = pool.TryAcquire();
		}
		const std::chrono::duration<double> later(static_cast<double>(firstSample) / kAhrptRate);
		block->Prepare({
			.firstSample = firstSample,
			.centerFrequency = kAhrptSdrFrequency,
			.time = kAhrptTime + std::chrono::duration_cast<std::chrono::system_clock::duration>(later),
			.jumped = std::exchange(hasJumped, false),
		}, dsp::SampleFormat::Cf32, static_cast<int>(samples.size()));
		std::ranges::copy(samples, block->WritableSamples().begin());
		firstSample += samples.size();
		return block;
	}

	// Cuts the samples into blocks
	template <class Send>
	void ForEachBlock(std::span<const std::complex<float>> samples, Send&& send)
	{
		while (!samples.empty())
		{
			const size_t count = std::min(samples.size(), static_cast<size_t>(kAhrptBlockSamples));
			send(MakeBlock(samples.first(count)));
			samples = samples.subspan(count);
		}
	}

	uint64_t firstSample = 0;
	bool hasJumped = false;
	dsp::BlockPool pool{kAhrptBlockSamples * sizeof(std::complex<float>)};
	const dsp::BlockPool::Reservation reservation = pool.Reserve(2);
	dsp::BlockStream stream; // for a module
};

// A processor without a thread of its own, with REC and a fake disk
struct AhrptProcessorTester
{
	AhrptProcessorTester() { processor.SetControl(control); }

	void Begin()
	{
		processor.ApplySettings();
		processor.StreamStarted(source.Info());
	}

	void Process(const base::Ref<dsp::Block>& block)
	{
		processor.ApplySettings();
		processor.Process(*block);
	}

	// As fast as the decode threads can take it, and until they are done
	void Send(std::span<const std::complex<float>> samples)
	{
		source.ForEachBlock(samples, [this](const base::Ref<dsp::Block>& block)
		{
			Process(block);
			WaitForDecoders(0.3f);
		});
		WaitForDecoders(0);
	}

	void WaitForDecoders(float fill)
	{
		while (processor.LatestStatus().decoding.fill > fill)
		{
			std::this_thread::sleep_for(1ms);
			Process(source.MakeBlock({}));
		}
	}

	// Presses or releases REC
	void Record(bool on)
	{
		control.recording = {.id = control.recording.id + (on ? 1u : 0u), .on = on};
		processor.SetControl(control);
	}

	// Until the file is complete
	std::vector<size_t> FrameNumbers(const AhrptSignal& signal)
	{
		CHECK(test::UpdateUntil(writer, [this] { return writer.Status().state == RecordingState::Off; }));
		const std::scoped_lock lock(disk->mutex);
		return NumbersOf(disk->bytes, signal);
	}

	static std::vector<size_t> NumbersOf(std::span<const std::byte> bytes, const AhrptSignal& signal)
	{
		std::vector<size_t> numbers;
		CHECK_EQUAL(bytes.size() % AhrptSignal::kFrameBytes, 0u);
		for (; bytes.size() >= AhrptSignal::kFrameBytes; bytes = bytes.subspan(AhrptSignal::kFrameBytes))
		{
			AhrptSignal::Frame frame;
			std::memcpy(frame.data(), bytes.data(), frame.size());
			const std::optional<size_t> number = signal.NumberOf(frame);
			CHECK(number.has_value());
			numbers.push_back(number.value_or(0));
		}
		return numbers;
	}

	test::FakeRecordingDiskScope disk;
	AhrptSource source;
	modules::MetopAhrptControl control = {.frequency = kAhrptFrequency};
	modules::RecordingWriter writer{"ahrpt disk", test::OpenFakeRecordingFile};
	MetopAhrptProcessor processor{writer};
};

static bool IsRowOfNumbers(std::span<const size_t> numbers)
{
	for (size_t i = 1; i < numbers.size(); ++i)
		if (numbers[i] != numbers[i - 1] + 1)
			return false;
	return !numbers.empty();
}

TEST(AhrptFileBeginsWithTheFirstGoodFrame)
{
	const AhrptSignal signal(100);
	AhrptProcessorTester tester;
	tester.Record(true);
	tester.Begin();
	tester.Send(MakeAhrptNoise(60));
	const uint64_t begin = tester.source.firstSample;
	CHECK_EQUAL(tester.disk->openCount.load(), 0);
	CHECK_EQUAL(tester.processor.LatestStatus().recording.requestId, 0u);
	CHECK(!tester.processor.LatestStatus().readings.hasSignal);
	CHECK(tester.processor.LatestStatus().isRunning);

	tester.Send(MakeAhrptSamples(signal));
	CHECK(tester.processor.LatestStatus().readings.hasSignal);
	CHECK_NEAR(tester.processor.LatestStatus().readings.snr, 9, 0.3);
	CHECK_EQUAL(tester.processor.LatestStatus().recording.requestId, 1u);
	tester.Send(MakeAhrptNoise(60));
	tester.Record(false);
	tester.processor.ApplySettings();
	CHECK(tester.FrameNumbers(signal).size() == 100);
	CHECK(IsRowOfNumbers(tester.FrameNumbers(signal)));

	const MetopAhrptStatus status = tester.processor.LatestStatus();
	CHECK_EQUAL(status.receivedFrames, 100u);
	CHECK_EQUAL(status.lostFrames, 0u);
	CHECK_EQUAL(tester.disk->finishCount, 1);
	CHECK_EQUAL(tester.disk->spec.frameBytes, 1024);
	CHECK_NEAR(tester.disk->spec.sampleRate, 427.25, 0.01);
	CHECK_EQUAL(tester.disk->captures.front().frequency, kAhrptFrequency);
	const auto time = tester.disk->captures.front().time;
	CHECK(time.has_value());
	const std::chrono::duration<double> later = time.value_or(kAhrptTime) - kAhrptTime;
	CHECK_NEAR(later.count(), (static_cast<double>(begin) + AhrptSignal::PlaceOf(0, kAhrptRate)) / kAhrptRate, 20e-6);
}

TEST(AhrptRecordsOnlyWhileRecIsOn)
{
	const AhrptSignal signal(330);
	const AhrptSamples samples = MakeAhrptSamples(signal);
	AhrptProcessorTester tester;
	tester.Begin();
	const size_t part = samples.size() / 3;
	tester.Send(std::span(samples).first(part));
	CHECK(tester.processor.LatestStatus().readings.hasSignal);
	CHECK_EQUAL(tester.processor.LatestStatus().receivedFrames, 0u);
	tester.Record(true);
	tester.Send(std::span(samples).subspan(part, part));
	tester.Record(false);
	tester.Send(std::span(samples).subspan(2 * part));
	const std::vector<size_t> numbers = tester.FrameNumbers(signal);
	CHECK(IsRowOfNumbers(numbers));
	// The decoder is a few windows behind at both ends, and each has 27 frames
	CHECK(numbers.size() > 110 - 27 && numbers.size() < 110 + 27);
	CHECK(numbers.front() > 70 && numbers.front() <= 111);
	CHECK_EQUAL(tester.disk->openCount.load(), 1);
	// The count stays until the next recording
	CHECK_EQUAL(tester.processor.LatestStatus().receivedFrames, numbers.size());
	CHECK(!tester.processor.LatestStatus().recording.isOver);
}

TEST(AhrptWithoutASignalLeavesNoFile)
{
	AhrptProcessorTester tester;
	tester.Record(true);
	tester.Begin();
	tester.Send(MakeAhrptNoise(60));
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	// Nothing has ended, so REC stays armed for the next run
	CHECK(!tester.processor.LatestStatus().recording.isOver);
	CHECK(!tester.processor.LatestStatus().isRunning);
	tester.Record(false);
	tester.processor.ApplySettings();
	tester.writer.Update();
	CHECK(tester.writer.Status().state == RecordingState::Off);
	CHECK_EQUAL(tester.disk->openCount.load(), 0);
}

TEST(AhrptRecordingEndsWithTheRun)
{
	const AhrptSignal signal(100);
	AhrptProcessorTester tester;
	tester.Record(true);
	tester.Begin();
	// No window is decoded before the end
	tester.source.ForEachBlock(MakeAhrptSamples(signal),
		[&tester](const base::Ref<dsp::Block>& block) { tester.Process(block); });
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	const std::vector<size_t> numbers = tester.FrameNumbers(signal);
	CHECK_EQUAL(numbers.size(), 100u);
	CHECK(IsRowOfNumbers(numbers));
	const MetopAhrptStatus status = tester.processor.LatestStatus();
	CHECK(status.recording.isOver && !status.isRunning && !status.readings.hasSignal);
	CHECK_EQUAL(status.receivedFrames, 100u);

	// The next run doesn't record by itself
	tester.Begin();
	tester.Send(MakeAhrptSamples(signal));
	CHECK_EQUAL(tester.disk->openCount.load(), 1);
	CHECK_EQUAL(tester.processor.LatestStatus().receivedFrames, 100u);
	tester.Record(false);
	tester.Record(true);
	tester.Send(MakeAhrptSamples(signal));
	CHECK_EQUAL(tester.processor.LatestStatus().recording.requestId, 2u);
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	// The last frames of the signal before are still in the windows when it begins
	CHECK(tester.processor.LatestStatus().receivedFrames >= 100);
	CHECK(tester.processor.LatestStatus().receivedFrames < 100 + 33);
}

TEST(AhrptCountsWhatIsLostBetweenTheFramesOfAFile)
{
	const AhrptSignal signal(200);
	const AhrptSamples samples = MakeAhrptSamples(signal);
	const auto place = [](double frame) { return static_cast<size_t>(AhrptSignal::PlaceOf(frame, kAhrptRate)); };
	AhrptProcessorTester tester;
	tester.Record(true);
	tester.Begin();
	tester.Send(std::span(samples).first(place(80.5)));
	tester.processor.SamplesLost(place(100.5) - place(80.5));
	tester.source.firstSample += place(100.5) - place(80.5);
	tester.Send(std::span(samples).subspan(place(100.5)));
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	CHECK_EQUAL(tester.FrameNumbers(signal).size(), 200u - 21);
	CHECK_EQUAL(tester.processor.LatestStatus().receivedFrames, 200u - 21);
	CHECK_EQUAL(tester.processor.LatestStatus().lostFrames, 21u);

	// The user jumps in a file
	tester.Record(false);
	tester.Record(true);
	tester.Begin();
	tester.Send(std::span(samples).first(place(80.5)));
	tester.source.hasJumped = true;
	tester.Send(std::span(samples).subspan(place(100.5)));
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	CHECK_EQUAL(tester.processor.LatestStatus().receivedFrames, 200u - 21);
	CHECK_EQUAL(tester.processor.LatestStatus().lostFrames, 0u);
}

TEST(AhrptCountsWhatTheDiskCantTake)
{
	const AhrptSignal signal(200);
	const AhrptSamples samples = MakeAhrptSamples(signal);
	AhrptProcessorTester tester;
	tester.Record(true);
	tester.Begin();
	tester.Send(std::span(samples).first(samples.size() / 2));
	CHECK(tester.processor.LatestStatus().receivedFrames > 60);
	{
		const std::scoped_lock lock(tester.disk->mutex);
		tester.disk->writeError = "Disk full";
	}
	CHECK(test::UpdateUntil(tester.writer, [&]
	{
		tester.Send(std::span(samples).first(kAhrptBlockSamples));
		static const std::vector<std::byte> filler(size_t{64} << 10);
		static_cast<void>(tester.writer.Write(filler));
		return tester.writer.Status().state == RecordingState::Failed;
	}));
	const uint64_t received = tester.processor.LatestStatus().receivedFrames;
	const uint64_t lost = tester.processor.LatestStatus().lostFrames;
	tester.Send(samples);
	CHECK_EQUAL(tester.processor.LatestStatus().receivedFrames, received);
	CHECK(tester.processor.LatestStatus().lostFrames >= lost + 190);
}

TEST(AhrptFollowsTheTuningButNotWhileItRecords)
{
	const AhrptSignal signal(300);
	const AhrptSamples samples = MakeAhrptSamples(signal);
	const size_t part = samples.size() / 3;
	AhrptProcessorTester tester;
	tester.control.frequency = kAhrptFrequency + 1e6;
	tester.processor.SetControl(tester.control);
	tester.Begin();
	tester.Send(std::span(samples).first(part));
	CHECK(!tester.processor.LatestStatus().readings.hasSignal);
	// 1.2 MHz from the end of the span, which is more than it needs, and less than the whole signal
	CHECK(!tester.processor.LatestStatus().isSpanNarrow);
	tester.control.frequency = kAhrptFrequency + 1.2e6;
	tester.processor.SetControl(tester.control);
	tester.Send(std::span(samples).first(10));
	CHECK(tester.processor.LatestStatus().isSpanNarrow);

	tester.control.frequency = kAhrptFrequency;
	tester.Record(true);
	tester.Send(std::span(samples).subspan(part, part));
	CHECK(tester.processor.LatestStatus().readings.hasSignal);
	CHECK(!tester.processor.LatestStatus().isSpanNarrow);
	CHECK(tester.processor.LatestStatus().receivedFrames > 60);
	// As when another source is chosen, and the last blocks of this one still wait
	tester.control.frequency = 100e6;
	tester.control.converter = {dsp::Converter::Mixing::SdrPlusLo, 5e6};
	tester.processor.SetControl(tester.control);
	tester.Send(std::span(samples).subspan(2 * part));
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	const std::vector<size_t> numbers = tester.FrameNumbers(signal);
	CHECK(IsRowOfNumbers(numbers));
	CHECK_EQUAL(numbers.back(), 299u);
}

TEST(AhrptGoesOnWithAnotherSampleRate)
{
	const AhrptSignal signal(100);
	const AhrptSamples samples = MakeAhrptSamples(signal);
	AhrptProcessorTester tester;
	tester.Record(true);
	tester.Begin();
	tester.Send(samples);
	tester.processor.StreamEnded(dsp::RunEnd::Restarting);
	CHECK(!tester.processor.LatestStatus().recording.isOver);
	tester.Begin();
	tester.Send(samples);
	CHECK_EQUAL(tester.processor.LatestStatus().lostFrames, 0u);
	// The run that should follow can't start
	tester.processor.StreamEnded(dsp::RunEnd::Restarting);
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	CHECK(tester.processor.LatestStatus().recording.isOver);
	CHECK_EQUAL(tester.FrameNumbers(signal).size(), 200u);
	CHECK_EQUAL(tester.disk->openCount.load(), 1);
}

static std::atomic<int> decodeThreadCount = 0;

static void CountDecodeThreads(std::string_view name, base::ThreadPriority)
{
	decodeThreadCount += name.starts_with("ahrpt decode") ? 1 : 0;
}

// The system raises the priority of only so many new threads in a while
TEST(AhrptKeepsItsDecodeThreadsFromRunToRun)
{
	const AhrptSignal signal(60, 4);
	const AhrptSamples samples = MakeAhrptSamples(signal);
	decodeThreadCount = 0;
	base::InstallThreadSetup(CountDecodeThreads);
	{
		AhrptProcessorTester tester;
		for (int run = 0; run < 3; ++run)
		{
			tester.Begin();
			tester.Send(samples);
			CHECK(tester.processor.LatestStatus().readings.hasSignal);
			tester.processor.StreamEnded(dsp::RunEnd::Stopped);
		}
	}
	base::InstallThreadSetup(nullptr);
	CHECK_EQUAL(decodeThreadCount.load(), 2);
}

TEST(AhrptAllocatesNothingWhileItReceives)
{
	const AhrptSignal signal(150);
	const AhrptSamples samples = MakeAhrptSamples(signal);
	AhrptProcessorTester tester;
	tester.Begin();
	uint64_t allocations = 0;
	int blocks = 0;
	tester.source.ForEachBlock(samples, [&](const base::Ref<dsp::Block>& block)
	{
		if (++blocks % 10 == 0)
			tester.Record(blocks % 20 == 0);
		const uint64_t before = test::AllocationCount();
		tester.processor.ApplySettings();
		tester.processor.Process(*block);
		if (blocks == 25)
			tester.processor.SamplesLost(100);
		tester.processor.LatestStatus();
		allocations += test::AllocationCount() - before;
		tester.WaitForDecoders(0.3f);
	});
	CHECK_EQUAL(allocations, 0u);
	CHECK(tester.processor.LatestStatus().receivedFrames > 0);
}

// A module with a source, and the blocks as fast as the module takes them
struct AhrptModuleTester
{
	AhrptModuleTester()
	{
		module.SetInput(&source.stream);
		module.SetCenter(kAhrptFrequency, {});
	}

	void Begin()
	{
		source.firstSample = 0;
		source.stream.BeginRun(source.Info(), source.pool);
	}

	void Send(std::span<const std::complex<float>> samples)
	{
		source.ForEachBlock(samples, [this](const base::Ref<dsp::Block>& block)
		{
			source.stream.Publish(block);
			module.Update();
			for (int waited = 1; module.Health().fill > 0.3f; ++waited)
			{
				std::this_thread::sleep_for(1ms);
				// The module tells how far its decoders are only when it gets a block. Too many would fill its queue.
				if (waited % 50 == 0)
					source.stream.Publish(source.MakeBlock({}));
				module.Update();
			}
		});
	}

	void End()
	{
		source.stream.AnnounceEnd();
		source.stream.EndRun(dsp::RunEnd::Stopped);
		source.stream.ReleaseRun();
	}

	bool UpdateUntilState(RecordingState state)
	{
		return test::UpdateUntil(module, [this, state] { return module.GetRecordingStatus().state == state; });
	}

	test::TestContext app;
	AhrptSource source;
	MetopAhrptModule module{app.context, 1};
};

TEST(AhrptModuleRecordsACaduFile)
{
	const test::TemporaryFolder folder;
	const AhrptSignal signal(150);
	AhrptModuleTester tester;
	MetopAhrptModule& module = tester.module;
	module.SetRecordingFolder(folder.Path() / "old");
	module.SetRecording(true);
	module.Update();
	CHECK(module.GetRecordingStatus().state == RecordingState::Armed);
	// Nothing is received yet, so everything can still change
	CHECK(!module.NeedsSdrLock() && module.CanTune());
	module.SetCenter(kAhrptFrequency + 1e3, {});
	CHECK_EQUAL(module.GetBand().center, kAhrptFrequency + 1e3);

	tester.Begin();
	CHECK(module.NeedsSdrLock() && !module.CanTune());
	module.SetCenter(100e6, {});
	CHECK_EQUAL(module.GetBand().center, kAhrptFrequency + 1e3);
	tester.Send(MakeAhrptNoise(40));
	CHECK(module.GetRecordingStatus().state == RecordingState::Armed);
	module.SetRecordingFolder(folder.Path() / "new");
	module.Update();
	tester.Send(MakeAhrptSamples(signal));
	CHECK(tester.UpdateUntilState(RecordingState::Recording));
	CHECK(test::UpdateUntil(module, [&module] { return !module.GetRecordingStatus().fileName.IsEmpty(); }));
	CHECK_EQUAL(module.GetRecordingStatus().fileName.View(), "2026-05-14 08-30-00 UTC MetOp AHRPT 1701.301 MHz.cadu");
	CHECK(module.Status().readings.hasSignal);

	// What is still being decoded goes into the file, and REC is released
	tester.End();
	CHECK(!module.NeedsSdrLock());
	CHECK(tester.UpdateUntilState(RecordingState::Off));
	CHECK(!std::filesystem::exists(folder.Path() / "old"));
	std::ifstream file(folder.Path() / "new" / "2026-05-14 08-30-00 UTC MetOp AHRPT 1701.301 MHz.cadu",
		std::ios::binary);
	const std::vector<char> text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	const std::vector<size_t> numbers = AhrptProcessorTester::NumbersOf(std::as_bytes(std::span(text)), signal);
	CHECK_EQUAL(numbers.size(), 150u);
	CHECK(IsRowOfNumbers(numbers));
	CHECK_EQUAL(module.Status().receivedFrames, 150u);
	CHECK_EQUAL(module.Health().gaps, 0u);

	tester.Begin();
	module.Update();
	CHECK(!module.NeedsSdrLock());
	CHECK(module.GetRecordingStatus().state == RecordingState::Off);
	module.SetRecording(true);
	CHECK(module.NeedsSdrLock());
	module.SetRecording(false);
	CHECK(!module.NeedsSdrLock());
	tester.End();
}

TEST(AhrptModuleFillsInAllItsMacros)
{
	const test::TemporaryFolder folder;
	AhrptModuleTester tester;
	const std::string all = test::PatternOfAllMacros(tester.module);
	tester.module.SetSettings({.recordingFolder = folder.Path() / all, .recordingName = all});
	tester.module.SetRecording(true);
	tester.Begin();
	tester.Send(MakeAhrptSamples(AhrptSignal(60)));
	tester.End();
	CHECK(tester.UpdateUntilState(RecordingState::Off));
	test::CheckAllMacrosAreFilledIn(folder.Path());
}

TEST(AhrptModuleFinishesItsRecordingWhenItIsClosed)
{
	const test::TemporaryFolder folder;
	const AhrptSignal signal(150);
	AhrptModuleTester tester;
	tester.module.SetRecordingFolder(folder.Path());
	tester.module.SetSettings({.label = "Sat", .recordingFolder = folder.Path(), .recordingName = "{label}"});
	tester.module.SetRecording(true);
	tester.Begin();
	tester.Send(MakeAhrptSamples(signal));
	tester.module.Close();
	CHECK(test::UpdateUntil(tester.module, [&tester] { return tester.module.IsClosed(); }));
	CHECK_EQUAL(std::filesystem::file_size(folder.Path() / "Sat.cadu"), 150u * 1024u);
	tester.End();
}

static std::atomic<bool> areAhrptDecodersHeldUp = false;

static void HoldUpAhrptDecoders(std::string_view name, base::ThreadPriority)
{
	if (name.starts_with("ahrpt decode"))
		areAhrptDecodersHeldUp.wait(true);
}

TEST(AhrptModuleTellsWhatItsDecodersAreTooSlowFor)
{
	areAhrptDecodersHeldUp = true;
	base::InstallThreadSetup(HoldUpAhrptDecoders);
	AhrptModuleTester tester;
	tester.Begin();
	const AhrptSamples samples = MakeAhrptNoise(330);
	tester.source.ForEachBlock(samples, [&tester](const base::Ref<dsp::Block>& block)
	{
		tester.source.stream.Publish(block);
		std::this_thread::sleep_for(2ms);
	});
	CHECK(test::UpdateUntil(tester.module, [&tester] { return tester.module.Health().gaps > 0; }));
	CHECK(tester.module.Health().fill > 0.99f);
	CHECK(tester.module.Health().lostSeconds > 0.05);
	areAhrptDecodersHeldUp = false;
	areAhrptDecodersHeldUp.notify_all();
	base::InstallThreadSetup(nullptr);
	tester.End();
	CHECK(test::UpdateUntil(tester.module, [&tester] { return !tester.module.Status().isRunning; }));
	CHECK_EQUAL(tester.module.Health().fill, 0.0f);
	// Until the next run
	CHECK(tester.module.Health().gaps > 0);
	tester.Begin();
	CHECK(test::UpdateUntil(tester.module, [&tester] { return tester.module.Status().isRunning; }));
	CHECK_EQUAL(tester.module.Health().gaps, 0u);
	tester.End();
}

TEST(AhrptModuleHasABandThatMayBeCutOff)
{
	test::TestContext app;
	MetopAhrptModule module(app.context, 1);
	module.SetCenter(1'707e6, {});
	const modules::Band band = module.GetBand();
	CHECK_EQUAL(band.center, 1'707e6);
	CHECK_NEAR(band.highEdge, 1'866'667, 1);
	CHECK_EQUAL(band.lowEdge, -band.highEdge);
	CHECK_EQUAL(band.Needed().Highest(), 1'708.1e6);
	CHECK_EQUAL(band.Needed().Lowest(), 1'705.9e6);
	CHECK(!module.CanSetEdges());
	module.SetEdge(modules::BandEdge::High, 1e6);
	CHECK_EQUAL(module.GetBand().highEdge, band.highEdge);
	CHECK_EQUAL(module.SnapStep(), 100e3);
	CHECK_EQUAL(module.ProposeBookmarkName(), "1707 MHz MetOp AHRPT");
	CHECK_EQUAL(module.Label(), "MetOp AHRPT");
	CHECK_EQUAL(MetopAhrptModule(app.context, 2).Label(), "MetOp AHRPT 2");
}

TEST(AhrptModuleSavesItsSettings)
{
	test::TestContext app;
	app.context.recordingFolder = "/default";
	MetopAhrptModule module(app.context, 1);
	CHECK(module.RecordingFolder() == "/default");
	const modules::MetopAhrptSettings settings = {.snapHz = 5'000, .label = "Metop", .recordingFolder = "/a/b",
		.recordingName = "{label}"};
	module.SetSettings(settings);
	CHECK(module.RecordingFolder() == "/a/b");

	MetopAhrptModule other(app.context, 2);
	CHECK(other.LoadState(module.SaveState(), modules::StateUse::Session).has_value());
	CHECK(other.Settings() == settings);
	// A bookmark leaves alone what isn't about the signal
	MetopAhrptModule third(app.context, 3);
	CHECK(!module.SaveBookmarkState().contains("recording") && !module.SaveBookmarkState().contains("label"));
	third.SetSettings({.label = "Mine", .recordingName = "x"});
	CHECK(third.LoadState(module.SaveBookmarkState(), modules::StateUse::Bookmark).has_value());
	CHECK(third.Settings() == modules::MetopAhrptSettings({.snapHz = 5'000, .label = "Mine", .recordingName = "x"}));
	// A new decoder takes over all but the label
	MetopAhrptModule added(app.context, 4);
	CHECK(added.LoadState(module.SaveState(), modules::StateUse::NewModule).has_value());
	CHECK(added.Settings() == modules::MetopAhrptSettings({.snapHz = 5'000, .recordingFolder = "/a/b",
		.recordingName = "{label}"}));

	// Damaged ones
	CHECK(!other.LoadState("{", modules::StateUse::Session).has_value());
	CHECK(other.Settings() == settings);
	CHECK(other.LoadState(R"({"snapHz": -1e300, "unknown": 1})", modules::StateUse::Session).has_value());
	CHECK_EQUAL(other.Settings().snapHz, 10.0);
	CHECK(other.Settings().label.empty());
	CHECK_EQUAL(other.Settings().recordingName, modules::kDefaultMetopAhrptRecordingName);
}
