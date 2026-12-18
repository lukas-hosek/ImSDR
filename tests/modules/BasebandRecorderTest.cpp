// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockPool.hpp"
#include "dsp/SampleConversion.hpp"
#include "io/SigMfReader.hpp"
#include "modules/recorder/BasebandRecorder.hpp"
#include "support/AllocationCounter.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/FakeSource.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <algorithm>
#include <chrono>
#include <complex>
#include <cstring>
#include <functional>
#include <random>
#include <set>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using modules::BasebandFormat;
using modules::BasebandRecorder;
using RecordingState = modules::RecordingStatus::State;

constexpr int kRecordedBlockSamples = 1000;
constexpr double kRecordedRate = 1e6;
constexpr auto kRecordedTime = std::chrono::sys_days{std::chrono::year{2026} / 1 / 1} + 10h;

static std::vector<std::byte> RandomBytes(size_t count, uint32_t seed = 1)
{
	std::mt19937 random(seed);
	std::vector<std::byte> bytes(count);
	for (std::byte& value : bytes)
		value = static_cast<std::byte>(random());
	return bytes;
}

// The processor, with a fake disk and no thread. It gets the blocks as its processing thread would hand them out.
struct BasebandProcessorTester
{
	explicit BasebandProcessorTester(dsp::SampleFormat format, int decimation = 1, float effectiveBits = 8)
		: format(format)
	{
		writer.SetTarget({.format = io::FileFormat::SigMf, .namePattern = "x", .label = "Baseband"});
		processor.ApplySettings();
		processor.StreamStarted({
			.format = format,
			.sampleRate = kRecordedRate,
			.maxBlockSamples = kRecordedBlockSamples,
			.decimation = decimation,
			.effectiveBits = effectiveBits,
		});
	}

	~BasebandProcessorTester() { processor.StreamEnded(dsp::RunEnd::Stopped); }

	void Press(BasebandFormat fileFormat = BasebandFormat::Native)
	{
		processor.SetControl({.format = fileFormat, .recording = {.id = ++pressCount, .on = true}});
	}

	void Release() { processor.SetControl({.recording = {.id = pressCount, .on = false}}); }

	void Process(std::span<const std::byte> bytes, dsp::BlockInfo info = {})
	{
		const base::Ref<dsp::Block> block = pool.TryAcquire();
		const int sampleCount = static_cast<int>(bytes.size()) / dsp::BytesPerSample(format);
		info.centerFrequency = 100e6;
		info.time = kRecordedTime + std::chrono::microseconds(sampleCount * blockCount);
		block->Prepare(info, format, sampleCount);
		std::ranges::copy(bytes, block->WritableBytes().begin());
		processor.ApplySettings();
		processor.Process(*block);
		++blockCount;
	}

	// The writer's buffer has its full size only once the disk thread has begun the file, while a test sends blocks
	// much faster than a source does
	void WaitForFile()
	{
		while (disk->openCount == 0)
			std::this_thread::sleep_for(1ms);
	}

	// Once the file is finished
	std::vector<std::byte> FileBytes()
	{
		Release();
		processor.ApplySettings();
		for (auto end = std::chrono::steady_clock::now() + 5s; std::chrono::steady_clock::now() < end;)
		{
			writer.Update();
			if (writer.Status().state == RecordingState::Off)
				break;
			std::this_thread::sleep_for(1ms);
		}
		CHECK(writer.Status().state == RecordingState::Off);
		const std::scoped_lock lock(disk->mutex);
		return disk->bytes;
	}

	test::FakeRecordingDiskScope disk;
	const dsp::SampleFormat format;
	modules::RecordingWriter writer{"recorder disk", test::OpenFakeRecordingFile};
	modules::BasebandProcessor processor{writer};
	dsp::BlockPool pool{kRecordedBlockSamples * sizeof(std::complex<float>)};
	dsp::BlockPool::Reservation reservation = pool.Reserve(2);
	uint32_t pressCount = 0;
	int blockCount = 0;
};

TEST(BasebandKeepsTheBytesAsReceived)
{
	for (const dsp::SampleFormat format :
		{dsp::SampleFormat::Ci8, dsp::SampleFormat::Cu8, dsp::SampleFormat::Ci16, dsp::SampleFormat::Cf32})
	{
		BasebandProcessorTester tester(format);
		const size_t blockBytes = kRecordedBlockSamples * static_cast<size_t>(dsp::BytesPerSample(format));
		const std::vector<std::byte> sent = RandomBytes(3 * blockBytes);
		tester.Press();
		for (size_t i = 0; i < 3; ++i)
			tester.Process(std::span(sent).subspan(i * blockBytes, blockBytes));
		CHECK(tester.FileBytes() == sent);
		CHECK(tester.disk->spec.sampleFormat == format);
		CHECK_EQUAL(tester.disk->spec.sampleRate, kRecordedRate);
		// The signal's time, not that of the recording
		CHECK_EQUAL(tester.disk->captures.size(), 1u);
		CHECK_EQUAL(tester.disk->captures[0].frequency, 100e6);
		CHECK(tester.disk->captures[0].time == kRecordedTime);
	}
}

// A converter whose LO is above the RF turns the spectrum upside down. The file has it upright.
TEST(BasebandTurnsMirroredSamplesUpright)
{
	for (const dsp::SampleFormat format : {dsp::SampleFormat::Ci8, dsp::SampleFormat::Ci16, dsp::SampleFormat::Cf32})
	{
		BasebandProcessorTester tester(format);
		const size_t bytesPerSample = static_cast<size_t>(dsp::BytesPerSample(format));
		const std::vector<std::byte> sent = RandomBytes(kRecordedBlockSamples * bytesPerSample);
		std::vector<std::byte> expected(sent.size());
		for (size_t i = 0; i < sent.size(); i += bytesPerSample)
		{
			const size_t half = bytesPerSample / 2;
			std::copy_n(&sent[i + half], half, &expected[i]);
			std::copy_n(&sent[i], half, &expected[i + half]);
		}
		tester.Press();
		tester.Process(sent, {.mirrored = true});
		CHECK(tester.FileBytes() == expected);
		CHECK(tester.disk->spec.sampleFormat == format);
	}
}

// For programs that can't read 8-bit samples
TEST(BasebandConvertsWhenTheUserAsksForIt)
{
	const std::vector<std::byte> sent = RandomBytes(2 * kRecordedBlockSamples);
	for (const bool isMirrored : {false, true})
	{
		BasebandProcessorTester tester(dsp::SampleFormat::Ci8);
		tester.Press(BasebandFormat::Ci16);
		tester.Process(sent, {.mirrored = isMirrored});
		const std::vector<std::byte> file = tester.FileBytes();
		CHECK(tester.disk->spec.sampleFormat == dsp::SampleFormat::Ci16);
		CHECK_EQUAL(file.size(), 4u * kRecordedBlockSamples);
		std::vector<int16_t> components(2 * kRecordedBlockSamples);
		std::memcpy(components.data(), file.data(), file.size());
		// 8 bits at full scale are exact in 16 bits: 1.0 is 16384
		bool isExact = true;
		for (size_t i = 0; i < components.size(); ++i)
		{
			const auto original = static_cast<int8_t>(sent[isMirrored ? i ^ 1 : i]);
			isExact &= components[i] == int16_t(original) * 128;
		}
		CHECK(isExact);
	}

	BasebandProcessorTester tester(dsp::SampleFormat::Ci8);
	tester.Press(BasebandFormat::Cf32);
	tester.Process(sent);
	const std::vector<std::byte> file = tester.FileBytes();
	CHECK(tester.disk->spec.sampleFormat == dsp::SampleFormat::Cf32);
	std::vector<std::complex<float>> samples(kRecordedBlockSamples), expected(kRecordedBlockSamples);
	std::memcpy(samples.data(), file.data(), file.size());
	dsp::ConvertToFloat(sent, dsp::SampleFormat::Ci8, false, expected);
	CHECK(samples == expected);
}

// Decimated samples are floats. ci16 holds them with room for filters that ring, as long as it is precise enough.
TEST(BasebandStoresDecimatedSamplesAsCi16)
{
	std::vector<std::complex<float>> sent(kRecordedBlockSamples);
	for (size_t i = 0; i < sent.size(); ++i)
		sent[i] = std::polar(0.9f, static_cast<float>(i) * 0.1f);
	const std::span<const std::byte> sentBytes = std::as_bytes(std::span(sent));
	{
		BasebandProcessorTester tester(dsp::SampleFormat::Cf32, 4, 9);
		tester.Press();
		tester.Process(sentBytes);
		const std::vector<std::byte> file = tester.FileBytes();
		CHECK(tester.disk->spec.sampleFormat == dsp::SampleFormat::Ci16);
		std::vector<int16_t> components(2 * sent.size());
		std::memcpy(components.data(), file.data(), file.size());
		CHECK_NEAR(components[0], 0.9 * 16384, 1);
		CHECK_NEAR(components[3], 0.9 * 16384 * std::sin(0.1), 1);
	}
	{
		BasebandProcessorTester tester(dsp::SampleFormat::Cf32, 4, 9);
		tester.Press();
		tester.Process(sentBytes, {.mirrored = true});
		const std::vector<std::byte> file = tester.FileBytes();
		std::vector<int16_t> components(2 * sent.size());
		std::memcpy(components.data(), file.data(), file.size());
		CHECK_NEAR(components[1], 0.9 * 16384, 1);
		CHECK_NEAR(components[2], 0.9 * 16384 * std::sin(0.1), 1);
	}
	{
		// An Airspy decimated by 64, which has more bits than ci16
		BasebandProcessorTester tester(dsp::SampleFormat::Cf32, 64, 15);
		tester.Press();
		tester.Process(sentBytes);
		CHECK(std::ranges::equal(tester.FileBytes(), sentBytes));
		CHECK(tester.disk->spec.sampleFormat == dsp::SampleFormat::Cf32);
	}
}

// Whatever interrupts the signal shows in the file as a new capture segment
TEST(BasebandBeginsASegmentAfterEveryGap)
{
	BasebandProcessorTester tester(dsp::SampleFormat::Ci8);
	const std::vector<std::byte> block = RandomBytes(2 * kRecordedBlockSamples);
	tester.Press();
	tester.Process(block);
	tester.WaitForFile();
	tester.Process(block);
	tester.processor.SamplesLost(500); // in the recorder's queue
	tester.Process(block);
	tester.Process(block, {.samplesLost = true}); // by the hardware, which doesn't say how many
	tester.Process(block, {.jumped = true}); // in a played file
	tester.Process(block, {.retuned = true});
	tester.Process(block);
	CHECK_EQUAL(tester.FileBytes().size(), 7 * block.size());
	const std::vector<io::SigMfCapture>& captures = tester.disk->captures;
	CHECK_EQUAL(captures.size(), 5u);
	CHECK_EQUAL(captures[1].firstSample, 2000u);
	CHECK(captures[1].globalIndex == 2500u);
	CHECK(captures[1].time == kRecordedTime + 2ms);
	CHECK_EQUAL(captures[2].firstSample, 3000u);
	CHECK(captures[2].globalIndex == 3500u);
	CHECK_EQUAL(captures[3].firstSample, 4000u);
	CHECK_EQUAL(captures[4].firstSample, 5000u);
}

// A disk that is too slow loses blocks, and the file goes on after them in a new segment
TEST(BasebandSkipsWhatTheDiskCantTake)
{
	BasebandProcessorTester tester(dsp::SampleFormat::Cf32);
	const std::vector<std::byte> block = RandomBytes(kRecordedBlockSamples * sizeof(std::complex<float>));
	tester.disk->isHeld = true;
	tester.Press();
	tester.Process(block);
	tester.WaitForFile();
	int sentBlocks = 1;
	// 4 s of samples and what the disk thread holds
	while (tester.writer.Health().gaps == 0 && sentBlocks < 6000)
	{
		tester.Process(block);
		++sentBlocks;
		tester.writer.Update();
	}
	CHECK_EQUAL(tester.writer.Health().gaps, 1u);
	for (int i = 0; i < 3; ++i)
		tester.Process(block);
	tester.disk->isHeld = false;
	const uint64_t waiting = tester.writer.Status().bytesWaiting;
	for (; tester.writer.Status().bytesWaiting > waiting / 2; tester.writer.Update())
		std::this_thread::sleep_for(1ms);
	tester.Process(block);
	const std::vector<std::byte> file = tester.FileBytes();
	const std::vector<io::SigMfCapture>& captures = tester.disk->captures;
	CHECK_EQUAL(captures.size(), 2u);
	// The lost blocks are missing in the file, and the segment's place in the signal shows it
	const uint64_t lostSamples = static_cast<uint64_t>(sentBlocks + 4) * kRecordedBlockSamples -
		file.size() / sizeof(std::complex<float>);
	CHECK(lostSamples >= 4u * kRecordedBlockSamples);
	CHECK_EQUAL(*captures[1].globalIndex, captures[1].firstSample + lostSamples);
	CHECK(std::ranges::equal(std::span(file).last(block.size()), block));
}

TEST(BasebandBeginsWithTheRunAndEndsWithIt)
{
	BasebandProcessorTester tester(dsp::SampleFormat::Ci8);
	const std::vector<std::byte> block = RandomBytes(2 * kRecordedBlockSamples);
	tester.processor.StreamEnded(dsp::RunEnd::Stopped);
	tester.Press();
	tester.processor.ApplySettings();
	CHECK_EQUAL(tester.processor.LatestProgress().requestId, 0u);
	const dsp::StreamInfo stream = {
		.format = dsp::SampleFormat::Ci8, .sampleRate = kRecordedRate, .maxBlockSamples = kRecordedBlockSamples};
	tester.processor.StreamStarted(stream);
	tester.Process(block);
	CHECK_EQUAL(tester.processor.LatestProgress().requestId, 1u);
	CHECK(!tester.processor.LatestProgress().isOver);
	// Another rate would need another file
	tester.processor.StreamEnded(dsp::RunEnd::Restarting);
	CHECK(tester.processor.LatestProgress().isOver);
	tester.processor.StreamStarted(stream);
	tester.Process(block);
	CHECK_EQUAL(tester.FileBytes().size(), block.size());
	CHECK_EQUAL(tester.disk->finishCount, 1);
}

TEST(BasebandRecordsWithoutAllocating)
{
	for (const BasebandFormat format : {BasebandFormat::Native, BasebandFormat::Ci16, BasebandFormat::Cf32})
	{
		BasebandProcessorTester tester(dsp::SampleFormat::Ci8);
		const std::vector<std::byte> block = RandomBytes(2 * kRecordedBlockSamples);
		tester.Press(format);
		tester.Process(block, {.mirrored = true});
		const size_t before = test::AllocationCount();
		for (int i = 0; i < 100; ++i)
		{
			tester.Process(block, {.mirrored = true});
			if (i % 10 == 0)
				tester.processor.SamplesLost(10);
		}
		CHECK_EQUAL(test::AllocationCount(), before);
	}
}

static bool UpdateRecorderUntilState(BasebandRecorder& recorder, RecordingState state)
{
	return test::UpdateUntil(recorder, [&] { return recorder.GetRecordingStatus().state == state; });
}

struct BasebandRecorderTester
{
	~BasebandRecorderTester()
	{
		recorder.SetInput(nullptr);
		recorder.Close();
		CHECK(test::UpdateUntil(recorder, [this] { return recorder.IsClosed(); }));
	}

	// So many blocks of the signal, which holds the count of each sample
	void Send(int blockCount)
	{
		for (int i = 0; i < blockCount; ++i)
		{
			std::vector<std::byte> bytes(2 * kRecordedBlockSamples);
			for (size_t b = 0; b < bytes.size(); ++b)
				bytes[b] = static_cast<std::byte>(sentBytes.size() + b);
			while (!source.PublishRecordBlock({.firstSample = sentBytes.size() / 2, .centerFrequency = 100e6,
				.time = kRecordedTime}, bytes))
				std::this_thread::sleep_for(1ms);
			sentBytes.insert(sentBytes.end(), bytes.begin(), bytes.end());
			// Slowly enough for the recorder's queue
			std::this_thread::sleep_for(1ms);
		}
	}

	std::vector<std::filesystem::path> Files() const
	{
		std::vector<std::filesystem::path> files;
		for (const auto& entry : std::filesystem::recursive_directory_iterator(folder.Path()))
			if (entry.path().extension() == ".sigmf-meta")
				files.push_back(entry.path());
		return files;
	}

	const modules::ModuleContext& Context()
	{
		app.context.recordingFolder = folder.Path() / "default";
		return app.context;
	}

	const test::TemporaryFolder folder;
	test::TestContext app;
	std::set<test::FakeSource*> instances;
	test::FakeSource source{"1", instances};
	BasebandRecorder recorder{Context()};
	std::vector<std::byte> sentBytes;
};

TEST(BasebandRecorderWritesASigMfFile)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	CHECK(recorder.AsRecordable() == &recorder);
	CHECK_EQUAL(recorder.TypeId(), "baseband");
	CHECK(!recorder.CanRecord());
	CHECK_EQUAL(recorder.Stream().sampleRate, 0.0);
	tester.source.recordStreamInfo.sampleRate = kRecordedRate;
	recorder.SetInput(&tester.source);
	CHECK(recorder.CanRecord());
	CHECK(recorder.FileFormat() == dsp::SampleFormat::Ci8);
	CHECK(recorder.RecordingFolder() == tester.folder.Path() / "default");

	// A name of the user's, set after REC was pressed
	recorder.SetRecording(true);
	recorder.Update();
	CHECK(recorder.GetRecordingStatus().state == RecordingState::Armed);
	modules::BasebandSettings settings = recorder.Settings();
	settings.recordingName = "{label}_{freq}_{rate}";
	recorder.SetSettings(settings);
	recorder.Update();
	tester.source.BeginRecordRun();
	tester.Send(20);
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Recording));
	recorder.SetRecording(false);
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
	tester.Send(2);
	tester.source.EndRecordRun();

	const std::vector<std::filesystem::path> files = tester.Files();
	CHECK_EQUAL(files.size(), 1u);
	CHECK_EQUAL(files.at(0).filename(), "Baseband_100000k_1M.sigmf-meta");
	auto reader = io::SigMfReader::Open(files.at(0));
	CHECK(reader.has_value());
	const io::SigMfMetadata& metadata = reader->Metadata();
	CHECK(metadata.format == dsp::SampleFormat::Ci8);
	CHECK_EQUAL(metadata.sampleRate, kRecordedRate);
	CHECK_EQUAL(metadata.description, "Fake radio");
	CHECK_EQUAL(metadata.captures.size(), 1u);
	CHECK(metadata.captures[0].time == kRecordedTime);
	// The beginning of the signal, up to where REC was released
	const uint64_t sampleCount = reader->SampleCount();
	CHECK(sampleCount >= 1000u && sampleCount <= 20'000u && sampleCount % 1000 == 0);
	std::vector<std::byte> bytes(2 * sampleCount);
	CHECK(reader->Read(0, bytes));
	CHECK(std::ranges::equal(bytes, std::span(tester.sentBytes).first(bytes.size())));
}

// The writer makes its buffer when a file begins, and the first blocks of a fast SDR come before that is done
TEST(BasebandRecorderKeepsTheFirstBlocks)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	constexpr int kBlockSamples = 131'072;
	tester.source.recordStreamInfo = {
		.format = dsp::SampleFormat::Ci8, .sampleRate = 20e6, .maxBlockSamples = kBlockSamples};
	recorder.SetSettings({.format = BasebandFormat::Cf32});
	recorder.SetInput(&tester.source);
	recorder.SetRecording(true);
	tester.source.BeginRecordRun();
	const std::vector<std::byte> block = RandomBytes(2 * kBlockSamples);
	for (int i = 0; i < 6; ++i)
		CHECK(tester.source.PublishRecordBlock({.centerFrequency = 100e6, .time = kRecordedTime}, block));
	tester.source.EndRecordRun();
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
	CHECK_EQUAL(recorder.Health().gaps, 0u);
	const auto reader = io::SigMfReader::Open(tester.Files().at(0));
	CHECK_EQUAL(reader->SampleCount(), 6u * kBlockSamples);
	CHECK_EQUAL(reader->Metadata().captures.size(), 1u);
	CHECK(reader->Metadata().captures[0].globalIndex.value_or(0) == 0u);
}

// A recording can't go on in another source
TEST(BasebandRecorderFinishesWhenTheSourceChanges)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	recorder.SetInput(&tester.source);
	recorder.SetRecording(true);
	tester.source.BeginRecordRun();
	tester.Send(10);
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Recording));
	recorder.SetInput(nullptr);
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
	CHECK(!recorder.CanRecord());
	tester.source.EndRecordRun();
	const std::vector<std::filesystem::path> files = tester.Files();
	CHECK_EQUAL(files.size(), 1u);
	// The blocks that were still queued came too
	CHECK_EQUAL(io::SigMfReader::Open(files.at(0))->SampleCount(), 10'000u);

	// Nothing has begun yet, so there is nothing to finish
	test::FakeSource other{"2", tester.instances};
	recorder.SetInput(&other);
	recorder.SetRecording(true);
	recorder.Update();
	CHECK(recorder.GetRecordingStatus().state == RecordingState::Armed);
	recorder.SetInput(&tester.source);
	CHECK(recorder.GetRecordingStatus().state == RecordingState::Off);
	CHECK_EQUAL(tester.Files().size(), 1u);
	recorder.SetInput(nullptr);
}

TEST(BasebandRecorderStopsWithTheSource)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	recorder.SetInput(&tester.source);
	recorder.SetRecording(true);
	tester.source.BeginRecordRun();
	tester.Send(5);
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Recording));
	tester.source.EndRecordRun();
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
	// The next Play doesn't record by itself
	tester.source.BeginRecordRun();
	tester.Send(5);
	recorder.Update();
	CHECK(recorder.GetRecordingStatus().state == RecordingState::Off);
	tester.source.EndRecordRun();
	CHECK_EQUAL(tester.Files().size(), 1u);
}

// Each press of REC makes a file, however soon it follows the last one
TEST(BasebandRecorderFollowsEveryPress)
{
	test::FakeRecordingDiskScope disk;
	test::TestContext app;
	app.context.openRecordingFile = test::OpenFakeRecordingFile;
	std::set<test::FakeSource*> instances;
	test::FakeSource source{"1", instances};
	BasebandRecorder recorder{app.context};
	recorder.SetInput(&source);
	source.BeginRecordRun();
	const std::vector<std::byte> block(2000);
	for (int press = 1; press <= 100; ++press)
	{
		recorder.SetRecording(true);
		CHECK(test::UpdateUntil(recorder, [&]
		{
			source.PublishRecordBlock({.firstSample = 0}, block);
			return disk->openCount == press;
		}));
		CHECK(UpdateRecorderUntilState(recorder, RecordingState::Recording));
		recorder.SetRecording(false);
		// Sometimes the next press comes before the file is finished
		if (press % 2 == 0)
			CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
	}
	source.EndRecordRun();
	recorder.Close();
	CHECK(test::UpdateUntil(recorder, [&] { return recorder.IsClosed(); }));
	CHECK_EQUAL(disk->finishCount, 100);
}

TEST(BasebandRecorderSavesItsSettings)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	recorder.SetSettings({.format = BasebandFormat::Cf32, .recordingFolder = "/somewhere", .recordingName = "x"});
	const std::string state = recorder.SaveState();
	CHECK(state.contains("\"cf32\""));
	recorder.SetSettings({});
	CHECK(recorder.LoadState(state, modules::StateUse::Session).has_value());
	CHECK(recorder.Settings().format == BasebandFormat::Cf32);
	CHECK(recorder.RecordingFolder() == "/somewhere");
	CHECK_EQUAL(recorder.Settings().recordingName, "x");

	// A bookmark of the whole span only tunes the SDR
	recorder.SetSettings({});
	CHECK(recorder.LoadState(state, modules::StateUse::Bookmark).has_value());
	CHECK(recorder.Settings() == modules::BasebandSettings{});
	CHECK(!recorder.LoadState("{", modules::StateUse::Session).has_value());
	tester.source.tunerFrequency = 98e6;
	recorder.SetInput(&tester.source);
	CHECK_EQUAL(recorder.ProposeBookmarkName(), "98 MHz Baseband");
}
