// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockPool.hpp"
#include "dsp/SampleConversion.hpp"
#include "io/BasebandReader.hpp"
#include "modules/recorder/BasebandRecorder.hpp"
#include "support/AllocationCounter.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/FakeSource.hpp"
#include "support/MacroPattern.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <algorithm>
#include <chrono>
#include <complex>
#include <cstring>
#include <functional>
#include <limits>
#include <numbers>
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
	explicit BasebandProcessorTester(dsp::SampleFormat format, int decimation = 1, float effectiveBits = 8,
		const modules::BasebandControl& control = {})
		: format(format), control(control)
	{
		writer.SetTarget({.format = io::FileFormat::SigMf, .namePattern = "x"});
		processor.SetControl(control);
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
		control.format = fileFormat;
		control.recording = {.id = control.recording.id + 1, .on = true};
		processor.SetControl(control);
	}

	void Release()
	{
		control.recording.on = false;
		processor.SetControl(control);
	}

	void Process(std::span<const std::byte> bytes, dsp::BlockInfo info = {})
	{
		const base::Ref<dsp::Block> block = pool.TryAcquire();
		const int sampleCount = static_cast<int>(bytes.size()) / dsp::BytesPerSample(format);
		if (info.centerFrequency == 0)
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
		for (auto end = std::chrono::steady_clock::now() + 30s; std::chrono::steady_clock::now() < end;)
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
	modules::BasebandControl control;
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

// 250 kHz of a span of 1 MHz
static const modules::BasebandControl kSliceControl = {
	.capture = modules::BasebandCapture::Slice, .sliceWidth = 250'000, .sliceCenter = 100.2e6};

// Two tones: one at 100.23 MHz, which is inside the slice, and one at 99.9 MHz
static std::vector<std::complex<float>> MakeSliceTestSamples(int blockCount)
{
	std::vector<std::complex<float>> samples(static_cast<size_t>(blockCount * kRecordedBlockSamples));
	for (size_t i = 0; i < samples.size(); ++i)
	{
		const double turns = static_cast<double>(i) / kRecordedRate * 2 * std::numbers::pi;
		samples[i] = static_cast<std::complex<float>>(
			std::polar(0.5, std::remainder(turns * 230e3, 2 * std::numbers::pi)) +
			std::polar(0.4, std::remainder(turns * -100e3, 2 * std::numbers::pi)));
	}
	return samples;
}

static std::span<const std::byte> SliceTestBlock(const std::vector<std::complex<float>>& samples, size_t block)
{
	return std::as_bytes(std::span(samples).subspan(block * kRecordedBlockSamples, kRecordedBlockSamples));
}

// The amplitude of a tone in the middle of a ci16 file, as the file's 1.0 is 16384
static double ToneInCi16File(const std::vector<std::byte>& file, double frequency, double sampleRate)
{
	std::vector<int16_t> components(file.size() / 2);
	std::memcpy(components.data(), file.data(), file.size());
	// Whole periods of 1 ms
	const size_t start = 500, count = components.size() / 2 / 250 * 250 - 1000;
	std::complex<double> sum;
	for (size_t i = start; i < start + count; ++i)
		sum += std::complex<double>(components[2 * i], components[2 * i + 1]) *
			std::polar(1.0, -2 * std::numbers::pi * frequency * static_cast<double>(i) / sampleRate);
	return std::abs(sum) / static_cast<double>(count) / 16384;
}

TEST(BasebandCutsOutASlice)
{
	const std::vector<std::complex<float>> samples = MakeSliceTestSamples(20);
	// While the converter changes, blocks may still come with the old one. The slice stays on its signal, and the file
	// tells the frequency as the block does.
	for (const dsp::Converter& converter : {dsp::Converter{}, {dsp::Converter::Mixing::SdrPlusLo, 1e9}})
	{
		BasebandProcessorTester tester(dsp::SampleFormat::Cf32, 1, 8, kSliceControl);
		tester.Press();
		for (size_t block = 0; block < 20; ++block)
			tester.Process(SliceTestBlock(samples, block),
				{.centerFrequency = converter.ToRf(100e6), .converter = converter});
		const std::vector<std::byte> file = tester.FileBytes();
		// Filtered floats, so there is no native format
		CHECK(tester.disk->spec.sampleFormat == dsp::SampleFormat::Ci16);
		CHECK_EQUAL(tester.disk->spec.sampleRate, 250e3);
		CHECK_EQUAL(tester.disk->captures.size(), 1u);
		CHECK_NEAR(tester.disk->captures[0].frequency, converter.ToRf(100.2e6), 1e-3);
		CHECK(tester.disk->captures[0].time == kRecordedTime);
		CHECK_NEAR(double(file.size()) / 4, 5000, 3);
		CHECK_NEAR(ToneInCi16File(file, 30e3, 250e3), 0.5, 0.005);
		// The other one would be folded to -50 kHz
		CHECK(ToneInCi16File(file, -50e3, 250e3) < 1e-4);
	}
}

TEST(BasebandStoresASliceInTheFormatThatHoldsIt)
{
	const std::vector<std::complex<float>> samples = MakeSliceTestSamples(1);
	const auto formatOf = [&samples](BasebandFormat format, float effectiveBits)
	{
		BasebandProcessorTester tester(dsp::SampleFormat::Cf32, 1, effectiveBits, kSliceControl);
		tester.Press(format);
		tester.Process(SliceTestBlock(samples, 0));
		tester.FileBytes();
		return tester.disk->spec.sampleFormat;
	};
	CHECK(formatOf(BasebandFormat::Native, 8) == dsp::SampleFormat::Ci16);
	// A quarter of the bandwidth makes one bit more
	CHECK(formatOf(BasebandFormat::Native, 12.9f) == dsp::SampleFormat::Ci16);
	CHECK(formatOf(BasebandFormat::Native, 13.1f) == dsp::SampleFormat::Cf32);
	CHECK(formatOf(BasebandFormat::Cf32, 8) == dsp::SampleFormat::Cf32);
}

// Right after a retune of the SDR, or in a file whose centre moves
TEST(BasebandSkipsWhatDoesNotHoldTheSlice)
{
	BasebandProcessorTester tester(dsp::SampleFormat::Cf32, 1, 8, kSliceControl);
	const std::vector<std::complex<float>> samples = MakeSliceTestSamples(1);
	const std::span<const std::byte> block = SliceTestBlock(samples, 0);
	tester.Press();
	tester.Process(block, {.centerFrequency = 98e6});
	CHECK_EQUAL(tester.processor.LatestProgress().requestId, 0u);
	// It touches the end of the span
	tester.Process(block, {.centerFrequency = 100.2e6 - 375e3});
	CHECK_EQUAL(tester.processor.LatestProgress().requestId, 1u);
	tester.WaitForFile();
	tester.Process(block, {.centerFrequency = 100.2e6 - 376e3});
	tester.Process(block, {.centerFrequency = 100.2e6 + 376e3});
	tester.Process(block);
	tester.processor.SamplesLost(4000);
	tester.Process(block);
	const size_t sampleCount = tester.FileBytes().size() / 4;
	CHECK_NEAR(double(sampleCount), 750, 3);
	const std::vector<io::SigMfCapture>& captures = tester.disk->captures;
	CHECK_EQUAL(captures.size(), 3u);
	CHECK(captures[0].time == kRecordedTime + 1ms);
	CHECK_NEAR(double(captures[1].firstSample), 250, 3);
	// So many samples of the slice are missing, not of the span
	CHECK_EQUAL(*captures[1].globalIndex, captures[1].firstSample + 500);
	CHECK_EQUAL(captures[1].frequency, 100.2e6);
	CHECK_EQUAL(*captures[2].globalIndex, captures[2].firstSample + 1500);
}

// The user can move it as soon as the source has stopped, when the last blocks of the file are still in the queue
TEST(BasebandKeepsTheSliceOfAnOpenFileInPlace)
{
	BasebandProcessorTester tester(dsp::SampleFormat::Cf32, 1, 8, kSliceControl);
	const std::vector<std::complex<float>> samples = MakeSliceTestSamples(20);
	tester.Press();
	for (size_t block = 0; block < 20; ++block)
	{
		tester.Process(SliceTestBlock(samples, block));
		// With the second one, half of the slice is outside the span
		tester.control.sliceCenter = block < 10 ? 100.1e6 : 99.5e6;
		tester.processor.SetControl(tester.control);
	}
	const std::vector<std::byte> file = tester.FileBytes();
	CHECK_NEAR(double(file.size()) / 4, 5000, 3);
	CHECK_NEAR(ToneInCi16File(file, 30e3, 250e3), 0.5, 0.005);
	CHECK_EQUAL(tester.disk->captures.size(), 1u);

	// The next file begins where the slice is now
	tester.control.sliceCenter = 100.1e6;
	tester.Press();
	tester.Process(SliceTestBlock(samples, 0));
	tester.FileBytes();
	CHECK_NEAR(tester.disk->captures[0].frequency, 100.1e6, 1e-3);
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
		BasebandProcessorTester tester(dsp::SampleFormat::Cf32, 1, 8, kSliceControl);
		const std::vector<std::byte> block(kRecordedBlockSamples * sizeof(std::complex<float>));
		tester.Press(format);
		tester.Process(block);
		const size_t before = test::AllocationCount();
		for (int i = 0; i < 100; ++i)
			tester.Process(block);
		CHECK_EQUAL(test::AllocationCount(), before);
	}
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
		app.context.basebandFolder = folder.Path() / "default";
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
	settings.recordingName = "{format}_{freq}_{rate}";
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
	CHECK_EQUAL(files.at(0).filename(), "ci8_100 MHz_1M.sigmf-meta");
	auto reader = io::BasebandReader::Open(files.at(0));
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

TEST(BasebandRecorderNamesItsRecordings)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	tester.source.recordStreamInfo.sampleRate = kRecordedRate;
	recorder.SetInput(&tester.source);
	const auto record = [&](const std::string& pattern, const std::filesystem::path& folder = {})
	{
		recorder.SetSettings({.recordingFolder = folder, .recordingName = pattern});
		recorder.SetRecording(true);
		tester.source.BeginRecordRun();
		// Connected once the thread has let go of the last recording's input
		CHECK(test::UpdateUntil(recorder, [&]
		{
			tester.Send(1);
			return recorder.GetRecordingStatus().state == RecordingState::Recording;
		}));
		tester.source.EndRecordRun();
		CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
		return std::string(recorder.GetRecordingStatus().fileName.View());
	};
	// There is only one recorder, so it has no label to tell
	CHECK_EQUAL(record("{label} {rate}"), "{label} 1M.sigmf-data");
	// An empty field shows the default pattern
	CHECK_EQUAL(record(""), "2026-01-01 10-00-00 UTC 1M 100 MHz.sigmf-data");

	const std::string all = test::PatternOfAllMacros(recorder);
	record(all, tester.folder.Path() / "all" / all);
	test::CheckAllMacrosAreFilledIn(tester.folder.Path() / "all");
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
	const auto reader = io::BasebandReader::Open(tester.Files().at(0));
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
	CHECK_EQUAL(io::BasebandReader::Open(files.at(0))->SampleCount(), 10'000u);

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

// The slice comes from the same stream as a radio's signal
// The user may choose the slice before the press of REC, or while the recorder waits for the source
static void CheckRecordedSlice(bool isChosenWhileArmed)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	tester.source.sampleRate = kRecordedRate;
	tester.source.recordStreamInfo.sampleRate = kRecordedRate;
	recorder.SetInput(&tester.source);
	CHECK(recorder.AsTunable() == nullptr);
	if (isChosenWhileArmed)
		recorder.SetRecording(true);
	recorder.SetSettings({.capture = modules::BasebandCapture::Slice, .sliceWidth = 500'000});
	CHECK(recorder.AsTunable() == &recorder);
	if (!isChosenWhileArmed)
		recorder.SetRecording(true);
	// Tuned while armed in both cases
	recorder.SetCenter(100.2e6, {});
	const modules::Band band = recorder.GetBand();
	CHECK_EQUAL(band.center, 100.2e6);
	CHECK_EQUAL(band.lowEdge, -250e3);
	CHECK_EQUAL(band.highEdge, 250e3);
	CHECK(!recorder.CanSetEdges());
	CHECK_EQUAL(recorder.Stream().sampleRate, 500e3);
	CHECK(recorder.FileFormat() == dsp::SampleFormat::Ci16);
	CHECK_EQUAL(recorder.ProposeBookmarkName(), "100.2 MHz IQ");

	const std::vector<std::complex<float>> samples = MakeSliceTestSamples(20);
	tester.source.dspProducer.BeginRun({.sampleRate = kRecordedRate, .maxBlockSamples = kRecordedBlockSamples});
	// Connected with the first frame after the change
	CHECK(test::UpdateUntil(recorder, [&]
	{
		tester.source.dspProducer.Publish({.centerFrequency = 100e6, .time = kRecordedTime},
			SliceTestBlock(samples, 0));
		return recorder.GetRecordingStatus().state == RecordingState::Recording;
	}));
	for (size_t block = 0; block < 20; ++block)
		CHECK(test::UpdateUntil(recorder, [&]
		{
			return tester.source.dspProducer.Publish({.centerFrequency = 100e6}, SliceTestBlock(samples, block));
		}));
	tester.source.dspProducer.EndRun();
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
	const auto reader = io::BasebandReader::Open(tester.Files().at(0));
	CHECK_EQUAL(reader->Metadata().sampleRate, 500e3);
	CHECK_EQUAL(reader->Metadata().captures.at(0).frequency, 100.2e6);
	CHECK_EQUAL(reader->Metadata().description, "Fake radio, DSP stream; cut out of a span of 1 MHz");
}

TEST(BasebandRecorderRecordsASlice)
{
	CheckRecordedSlice(false);
	CheckRecordedSlice(true);
}

TEST(BasebandRecorderNeedsRoomForTheSlice)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	const modules::BasebandSettings slice = {.capture = modules::BasebandCapture::Slice, .sliceWidth = 4'000'000};
	recorder.SetSettings(slice);
	CHECK(!recorder.CanRecord());
	CHECK(!recorder.IsSliceTooWide());
	tester.source.sampleRate = 4e6;
	tester.source.recordStreamInfo.sampleRate = 4e6;
	recorder.SetInput(&tester.source);
	CHECK(recorder.CanRecord());
	recorder.SetRecording(true);
	recorder.Update();
	CHECK(recorder.GetRecordingStatus().state == RecordingState::Armed);
	// The user changes the rate before the source starts
	tester.source.sampleRate = 2e6;
	tester.source.recordStreamInfo.sampleRate = 2e6;
	CHECK(recorder.IsSliceTooWide());
	CHECK(!recorder.CanRecord());
	recorder.Update();
	CHECK(recorder.GetRecordingStatus().state == RecordingState::Off);
	// The whole span always fits
	recorder.SetSettings({});
	CHECK(recorder.CanRecord());
	// Only these widths exist
	recorder.SetSettings({.capture = modules::BasebandCapture::Slice, .sliceWidth = 1'400'000});
	CHECK_EQUAL(recorder.Settings().sliceWidth, 1'000'000);
	recorder.SetSettings({.sliceWidth = std::numeric_limits<int>::min()});
	CHECK_EQUAL(recorder.Settings().sliceWidth, 500'000);
	recorder.SetSettings({.sliceWidth = std::numeric_limits<int>::max()});
	CHECK_EQUAL(recorder.Settings().sliceWidth, 8'000'000);
}

TEST(BasebandRecorderSavesItsSettings)
{
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	recorder.SetSettings({.format = BasebandFormat::Cf32, .recordingFolder = "/somewhere", .recordingName = "x"});
	std::string state = recorder.SaveState();
	CHECK(state.contains("\"cf32\""));
	CHECK(state.contains("\"full\""));
	recorder.SetSettings({});
	CHECK(recorder.LoadState(state, modules::StateUse::Session).has_value());
	CHECK(recorder.Settings().format == BasebandFormat::Cf32);
	CHECK(recorder.RecordingFolder() == "/somewhere");
	CHECK_EQUAL(recorder.Settings().recordingName, "x");

	// A bookmark of the whole span only tunes the SDR
	recorder.SetSettings({});
	CHECK(recorder.LoadState(state, modules::StateUse::Bookmark).has_value());
	CHECK(recorder.Settings() == modules::BasebandSettings{});
	// That of a slice brings its width, but not how it is recorded. The engine tunes it.
	const modules::BasebandSettings slice = {.capture = modules::BasebandCapture::Slice, .sliceWidth = 2'000'000,
		.format = BasebandFormat::Cf32, .recordingFolder = "/somewhere", .recordingName = "x"};
	recorder.SetSettings(slice);
	state = recorder.SaveState();
	const std::string bookmark = recorder.SaveBookmarkState();
	CHECK(!bookmark.contains("recording") && !bookmark.contains("format"));
	recorder.SetSettings({});
	CHECK(recorder.LoadState(bookmark, modules::StateUse::Bookmark).has_value());
	CHECK((recorder.Settings() ==
		modules::BasebandSettings{.capture = modules::BasebandCapture::Slice, .sliceWidth = 2'000'000}));
	CHECK(recorder.LoadState(state, modules::StateUse::Session).has_value());
	CHECK(recorder.Settings() == slice);
	recorder.SetSettings({});
	CHECK(!recorder.LoadState("{", modules::StateUse::Session).has_value());
	tester.source.tunerFrequency = 98e6;
	recorder.SetInput(&tester.source);
	CHECK_EQUAL(recorder.ProposeBookmarkName(), "98 MHz Baseband");
}

TEST(BasebandRecorderLocksItsSettingsWhileItRecords)
{
	using enum modules::SourceState;
	BasebandRecorderTester tester;
	BasebandRecorder& recorder = tester.recorder;
	const modules::BasebandSettings slice = {.capture = modules::BasebandCapture::Slice, .sliceWidth = 500'000,
		.format = modules::BasebandFormat::Ci16};
	const modules::BasebandSettings other = {.sliceWidth = 1'000'000, .format = modules::BasebandFormat::Cf32,
		.recordingFolder = tester.folder.Path() / "other", .recordingName = "{label}"};
	const std::string otherJson = [&]
	{
		recorder.SetSettings(other);
		return recorder.SaveState();
	}();
	recorder.SetRecording(true);
	CHECK(!recorder.NeedsSdrLock()); // nothing to lock without a source
	recorder.SetInput(&tester.source);

	for (const bool isOn : {false, true})
	{
		for (const modules::SourceState state : {Unavailable, Stopped, Starting, Running, Stopping})
		{
			tester.source.status.state = Stopped;
			recorder.SetSettings(slice);
			recorder.SetCenter(100e6, {});
			recorder.SetRecording(isOn);
			tester.source.status.state = state;
			const bool isLocked = isOn && (state == Starting || state == Running);
			CHECK_EQUAL(recorder.NeedsSdrLock(), isLocked);
			CHECK_EQUAL(recorder.CanTune(), !isLocked);

			recorder.SetCenter(101e6, {});
			CHECK_EQUAL(recorder.GetBand().center, isLocked ? 100e6 : 101e6);
			CHECK_EQUAL(recorder.LoadState(otherJson, modules::StateUse::Session).has_value(), !isLocked);
			CHECK_EQUAL(recorder.LoadState(otherJson, modules::StateUse::Bookmark).has_value(), !isLocked);
			CHECK_EQUAL(recorder.Settings() == slice, isLocked);
			// The folder and the name are for the next file anyway
			recorder.SetSettings(other);
			modules::BasebandSettings expected = other;
			if (isLocked)
			{
				expected.capture = slice.capture;
				expected.sliceWidth = slice.sliceWidth;
				expected.format = slice.format;
			}
			CHECK(recorder.Settings() == expected);
		}
	}
	// The release ends it at once, even if the file isn't finished yet
	tester.source.status.state = Running;
	CHECK(recorder.NeedsSdrLock());
	recorder.SetRecording(false);
	CHECK(!recorder.NeedsSdrLock());
	tester.source.status.state = Stopped;
}

// Otherwise the source would wait for ever for the blocks that the closed recorder has, and the app wouldn't end
TEST(BasebandRecorderTakesNothingOnceItIsClosed)
{
	for (const bool isRecording : {false, true})
	{
		BasebandRecorderTester tester;
		BasebandRecorder& recorder = tester.recorder;
		recorder.SetInput(&tester.source);
		recorder.SetRecording(true);
		recorder.Update();
		tester.source.BeginRecordRun();
		if (isRecording)
		{
			tester.Send(5);
			CHECK(UpdateRecorderUntilState(recorder, RecordingState::Recording));
		}
		recorder.Close();
		CHECK(test::UpdateUntil(recorder, [&] { return recorder.IsClosed(); }));
		recorder.SetRecording(true);
		for (int i = 0; i < 5; ++i)
		{
			recorder.Update();
			tester.Send(1);
		}
		CHECK(recorder.GetRecordingStatus().state == RecordingState::Off);
		CHECK(!recorder.NeedsSdrLock());
		tester.source.EndRecordRun();
		CHECK(tester.source.IsRecordStreamIdle());
		CHECK_EQUAL(tester.Files().size(), isRecording ? 1u : 0u);
		if (isRecording)
			CHECK_EQUAL(io::BasebandReader::Open(tester.Files().at(0))->SampleCount(), 5000u);
	}
}

// The file gets the blocks that are still queued, whatever is set meanwhile. Then REC is released.
TEST(BasebandRecorderFinishesWhileItsSettingsChange)
{
	test::FakeRecordingDiskScope disk;
	test::TestContext app;
	app.context.openRecordingFile = test::OpenFakeRecordingFile;
	std::set<test::FakeSource*> instances;
	constexpr int kBlockSamples = 131'072;
	constexpr int kQueuedBlocks = 8;
	const std::vector<std::byte> block = RandomBytes(2 * kBlockSamples);
	for (int round = 0; round < 30; ++round)
	{
		const bool isClosing = round % 3 == 2;
		test::FakeSource source{"1", instances};
		source.recordStreamInfo = {
			.format = dsp::SampleFormat::Ci8, .sampleRate = 20e6, .maxBlockSamples = kBlockSamples};
		source.sampleRate = 20e6;
		BasebandRecorder recorder{app.context};
		// Takes longer than a copy, so that the thread is still busy below
		recorder.SetSettings({.format = BasebandFormat::Cf32});
		recorder.SetInput(&source);
		recorder.SetRecording(true);
		source.status.state = modules::SourceState::Running;
		source.BeginRecordRun();
		CHECK(source.PublishRecordBlock({}, block));
		CHECK(UpdateRecorderUntilState(recorder, RecordingState::Recording));
		// By then the disk thread has made the buffer for the file
		CHECK(test::UpdateUntil(recorder, [&] { return disk->openCount == round + 1; }));
		CHECK(recorder.NeedsSdrLock());
		for (int i = 1; i <= kQueuedBlocks; ++i)
			CHECK(source.PublishRecordBlock({.firstSample = uint64_t(i) * kBlockSamples}, block));
		source.status.state = modules::SourceState::Stopping;
		if (isClosing)
			recorder.Close();
		else if (round % 3 == 0)
			recorder.SetSettings({.capture = modules::BasebandCapture::Slice});
		else
			recorder.SetInput(nullptr);
		recorder.Update();
		recorder.SetCenter(101e6, {});
		CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
		source.EndRecordRun();
		{
			const std::scoped_lock lock(disk->mutex);
			CHECK_EQUAL(disk->bytes.size(), (1 + kQueuedBlocks) * 4 * block.size());
			disk->bytes.clear();
		}
		if (isClosing)
		{
			CHECK(test::UpdateUntil(recorder, [&] { return recorder.IsClosed(); }));
			continue;
		}

		// Released: the next run isn't locked, and the next press has a file of its own
		recorder.SetInput(&source);
		source.status.state = modules::SourceState::Running;
		CHECK(test::UpdateUntil(recorder, [&] { return !recorder.NeedsSdrLock(); }));
		recorder.SetRecording(true);
		CHECK(recorder.GetRecordingStatus().state == RecordingState::Armed);
		recorder.SetInput(nullptr);
		recorder.Close();
		CHECK(test::UpdateUntil(recorder, [&] { return recorder.IsClosed(); }));
	}
}

// A file that still waits for a slow disk is shown again when the next press is taken back
TEST(BasebandRecorderShowsWhatItStillFinishes)
{
	test::FakeRecordingDiskScope disk;
	test::TestContext app;
	app.context.openRecordingFile = test::OpenFakeRecordingFile;
	std::set<test::FakeSource*> instances;
	test::FakeSource source{"1", instances};
	BasebandRecorder recorder{app.context};
	recorder.SetInput(&source);
	recorder.SetRecording(true);
	source.BeginRecordRun();
	CHECK(source.PublishRecordBlock({}, std::vector<std::byte>(2000)));
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Recording));
	CHECK(test::UpdateUntil(recorder, [&] { return disk->openCount == 1; }));
	disk->isHeld = true;
	source.EndRecordRun();
	// REC is released a moment after the file begins to be finished. Until then, a press changes nothing.
	CHECK(test::UpdateUntil(recorder, [&]
	{
		recorder.SetRecording(true);
		return recorder.GetRecordingStatus().state == RecordingState::Armed;
	}));
	recorder.SetRecording(false);
	recorder.Update();
	CHECK(recorder.GetRecordingStatus().state == RecordingState::Finishing);
	CHECK(recorder.GetRecordingStatus().bytesWaiting > 0);
	disk->isHeld = false;
	CHECK(UpdateRecorderUntilState(recorder, RecordingState::Off));
	recorder.Close();
	CHECK(test::UpdateUntil(recorder, [&] { return recorder.IsClosed(); }));
}

// REC makes a new queue with every press, but the losses are those of the whole run
TEST(BasebandRecorderKeepsItsLossesUntilTheNextRun)
{
	test::FakeRecordingDiskScope disk;
	test::TestContext app;
	app.context.openRecordingFile = test::OpenFakeRecordingFile;
	std::set<test::FakeSource*> instances;
	test::FakeSource source{"1", instances};
	source.recordStreamInfo.sampleRate = 1000; // the queue then has room for four blocks
	BasebandRecorder recorder{app.context};
	recorder.SetInput(&source);
	const std::vector<std::byte> block(2000);
	const auto loseBlocks = [&]
	{
		const uint32_t before = recorder.Health().gaps;
		recorder.SetRecording(true);
		// Much faster than the thread can take them
		CHECK(test::UpdateUntil(recorder, [&]
		{
			for (int i = 0; i < 100; ++i)
				source.PublishRecordBlock({}, block);
			return recorder.Health().gaps > before;
		}));
		const uint32_t gaps = recorder.Health().gaps;
		recorder.SetRecording(false);
		recorder.Update();
		CHECK(recorder.Health().gaps >= gaps);
		CHECK(recorder.Health().lostSeconds > 0);
		// Only the losses stay
		CHECK(test::UpdateUntil(recorder, [&] { return recorder.Health().fill == 0; }));
		return gaps;
	};
	source.BeginRecordRun();
	recorder.Update();
	const uint32_t first = loseBlocks();
	CHECK(loseBlocks() > first);
	source.EndRecordRun();
	recorder.Update();
	CHECK(recorder.Health().gaps > first);

	source.BeginRecordRun();
	recorder.Update();
	CHECK_EQUAL(recorder.Health().gaps, 0u);
	CHECK_EQUAL(recorder.Health().lostSeconds, 0.0);
	static_cast<void>(loseBlocks());
	source.EndRecordRun();

	// Another source has nothing to do with them
	test::FakeSource other{"2", instances};
	recorder.SetInput(&other);
	recorder.Update();
	CHECK_EQUAL(recorder.Health().gaps, 0u);
	recorder.SetInput(nullptr);
	recorder.Close();
	CHECK(test::UpdateUntil(recorder, [&] { return recorder.IsClosed(); }));
}
