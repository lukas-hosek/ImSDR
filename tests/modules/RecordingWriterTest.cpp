// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SigMfReader.hpp"
#include "io/WavWriter.hpp"
#include "modules/RecordingWriter.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Ci16Samples.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>

using namespace std::chrono_literals;
using State = modules::RecordingStatus::State;

static const std::chrono::system_clock::time_point kWriterTestTime =
	std::chrono::sys_days(std::chrono::year_month_day(2026y, std::chrono::December, 13d)) + 8h;

// A disk that a test can hold up, and that keeps what is written to it
struct FakeRecordingDisk
{
	std::mutex mutex;
	std::vector<std::byte> bytes;
	std::vector<io::SigMfCapture> captures;
	io::RecordingFileSpec spec;
	std::string writeError; // for the next write
	int finishCount = 0;
	std::atomic<int> openCount = 0;
	std::atomic<bool> isHeld = false;
};

static FakeRecordingDisk* gFakeRecordingDisk = nullptr;

class FakeRecordingFile final : public io::IRecordingFile
{
public:
	const std::filesystem::path& Path() const override { return _path; }

	std::expected<void, std::string> BeginSegment(const io::SigMfCapture& capture) override
	{
		const std::scoped_lock lock(gFakeRecordingDisk->mutex);
		gFakeRecordingDisk->captures.push_back(capture);
		return {};
	}

	std::expected<void, std::string> Write(std::span<const std::byte> samples) override
	{
		while (gFakeRecordingDisk->isHeld)
			std::this_thread::sleep_for(1ms);
		const std::scoped_lock lock(gFakeRecordingDisk->mutex);
		if (!gFakeRecordingDisk->writeError.empty())
			return std::unexpected(std::exchange(gFakeRecordingDisk->writeError, ""));
		gFakeRecordingDisk->bytes.insert(gFakeRecordingDisk->bytes.end(), samples.begin(), samples.end());
		return {};
	}

	std::expected<void, std::string> Flush() override { return {}; }

	std::expected<void, std::string> Finish() override
	{
		const std::scoped_lock lock(gFakeRecordingDisk->mutex);
		++gFakeRecordingDisk->finishCount;
		return {};
	}

private:
	std::filesystem::path _path = "fake.sigmf-data";
};

static std::expected<std::unique_ptr<io::IRecordingFile>, std::string> OpenFakeRecordingFile(
	const io::RecordingFileSpec& spec, const io::SigMfCapture& first)
{
	{
		const std::scoped_lock lock(gFakeRecordingDisk->mutex);
		gFakeRecordingDisk->spec = spec;
		gFakeRecordingDisk->captures.assign(1, first);
	}
	++gFakeRecordingDisk->openCount;
	return std::make_unique<FakeRecordingFile>();
}

// Installs the fake disk for one test
class FakeRecordingDiskScope final
{
public:
	FakeRecordingDiskScope() { gFakeRecordingDisk = &_disk; }
	~FakeRecordingDiskScope() { gFakeRecordingDisk = nullptr; }

	FakeRecordingDisk* operator->() { return &_disk; }

private:
	FakeRecordingDisk _disk;
};

static bool UpdateWriterUntil(modules::RecordingWriter& writer, const std::function<bool()>& isDone)
{
	for (auto end = std::chrono::steady_clock::now() + 5s; std::chrono::steady_clock::now() < end;)
	{
		writer.Update();
		if (isDone())
			return true;
		std::this_thread::sleep_for(1ms);
	}
	return false;
}

static bool UpdateWriterUntilState(modules::RecordingWriter& writer, State state)
{
	return UpdateWriterUntil(writer, [&] { return writer.Status().state == state; });
}

static modules::RecordingStart MakeWriterStart(double sampleRate = 1e6)
{
	return {
		.format = dsp::SampleFormat::Ci16,
		.sampleRate = sampleRate,
		.centerFrequency = 100e6,
		.time = kWriterTestTime,
	};
}

static std::vector<std::byte> ReadWriterTestFile(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	std::vector<char> text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	const auto* bytes = reinterpret_cast<const std::byte*>(text.data());
	return std::vector<std::byte>(bytes, bytes + text.size());
}

TEST(RecordingWriterWritesSamplesAndSegments)
{
	const test::TemporaryFolder folder;
	modules::RecordingWriter writer("Disk");
	writer.Update();
	CHECK(writer.Status().state == State::Off);
	writer.SetTarget({
		.format = io::FileFormat::SigMf,
		.folder = folder.Path() / "Recordings",
		.namePattern = "{label}_{freq}",
		.label = "Radio 1",
		.description = "Test",
	});
	writer.BeginFile(MakeWriterStart());
	writer.Update();
	CHECK(writer.Status().state == State::Recording);
	CHECK(writer.Write(test::MakeCi16Samples(0, 3000)));
	// Two in a row become one, after the gaps of both
	writer.BeginSegment({.format = dsp::SampleFormat::Ci16, .sampleRate = 1e6, .centerFrequency = 100e6,
		.skippedSamples = 500, .time = kWriterTestTime + 1s});
	writer.BeginSegment({.format = dsp::SampleFormat::Ci16, .sampleRate = 1e6, .centerFrequency = 100e6,
		.skippedSamples = 200, .time = kWriterTestTime + 2s});
	CHECK(writer.Write(test::MakeCi16Samples(3700, 1000)));
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));

	const modules::RecordingStatus& status = writer.Status();
	CHECK_EQUAL(status.fileName.View(), "Radio 1_100000k.sigmf-data");
	CHECK_EQUAL(status.bytes, 16'000u);
	CHECK_NEAR(status.seconds, 0.004, 1e-9);
	CHECK_EQUAL(status.bytesWaiting, 0u);
	CHECK_EQUAL(status.lostSamples, 0u);
	CHECK(status.error.IsEmpty());

	auto reader = io::SigMfReader::Open(folder.Path() / "Recordings" / "Radio 1_100000k.sigmf-meta");
	CHECK(reader.has_value());
	CHECK_EQUAL(reader->Metadata().description, "Test");
	CHECK_EQUAL(reader->Metadata().captures.size(), 2u);
	CHECK(reader->Metadata().captures[0].time == kWriterTestTime);
	CHECK_EQUAL(reader->Metadata().captures[1].firstSample, 3000u);
	CHECK(reader->Metadata().captures[1].globalIndex == 3700u);
	CHECK(reader->Metadata().captures[1].time == kWriterTestTime + 2s);
	std::vector<std::byte> samples(4000 * 4);
	CHECK(reader->Read(0, samples));
	std::vector<std::byte> expected = test::MakeCi16Samples(0, 3000);
	std::ranges::copy(test::MakeCi16Samples(3700, 1000), std::back_inserter(expected));
	CHECK(samples == expected);
}

TEST(RecordingWriterFinishesWhileTheDiskIsBehind)
{
	FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart());
	CHECK(UpdateWriterUntil(writer, [&] { return disk->openCount == 1; }));
	disk->isHeld = true;
	for (int block = 0; block < 100; ++block)
		CHECK(writer.Write(test::MakeCi16Samples(block * 1000, 1000)));
	writer.EndFile();
	writer.Update();
	CHECK(writer.Status().state == State::Finishing);
	CHECK(writer.Status().bytesWaiting > 300'000);
	CHECK(writer.Health().fill > 0);

	disk->isHeld = false;
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(writer.Status().bytesWaiting, 0u);
	CHECK(disk->bytes == test::MakeCi16Samples(0, 100'000));
	CHECK_EQUAL(disk->finishCount, 1);
}

TEST(RecordingWriterHearsOfAFileAtOnce)
{
	FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", OpenFakeRecordingFile);
	// Before a piece is full: at a high rate, the few pieces that always exist last only a moment
	const auto begin = std::chrono::steady_clock::now();
	writer.BeginFile(MakeWriterStart());
	CHECK(UpdateWriterUntil(writer, [&] { return disk->openCount == 1; }));
	CHECK(std::chrono::steady_clock::now() - begin < 500ms);

	CHECK(writer.Write(test::MakeCi16Samples(0, 100)));
	writer.BeginSegment(MakeWriterStart());
	const auto segment = std::chrono::steady_clock::now();
	CHECK(UpdateWriterUntil(writer, [&]
	{
		const std::scoped_lock lock(disk->mutex);
		return disk->captures.size() == 2;
	}));
	CHECK(std::chrono::steady_clock::now() - segment < 500ms);
	writer.EndFile();
}

// Each file gets 4 s of its own rate, and gives it back when it ends
TEST(RecordingWriterBufferFitsEachFile)
{
	FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", OpenFakeRecordingFile);
	const auto acceptedWhileHeld = [&](double sampleRate, bool isHeld)
	{
		writer.BeginFile(MakeWriterStart(sampleRate));
		const int fileNumber = disk->openCount + 1;
		CHECK(UpdateWriterUntil(writer, [&] { return disk->openCount == fileNumber; }));
		disk->isHeld = isHeld;
		size_t accepted = 0;
		// Without the disk held, most pieces are still waiting to be filled when the file ends
		for (int block = 0; isHeld || block < 10; ++block)
		{
			if (!writer.Write(test::MakeCi16Samples(0, 1000)))
				break;
			accepted += 4000;
		}
		disk->isHeld = false;
		writer.EndFile();
		CHECK(UpdateWriterUntilState(writer, State::Off));
		return accepted;
	};
	const auto checkAudioBuffer = [](size_t accepted)
	{
		// Four pieces of 64 KiB always exist
		CHECK(accepted >= 4 * 192'000);
		CHECK(accepted <= 4 * 192'000 + 5 * 65'536);
	};
	acceptedWhileHeld(1e6, false);
	checkAudioBuffer(acceptedWhileHeld(48'000, true));
	CHECK(acceptedWhileHeld(1e6, true) > 16'000'000);
	checkAudioBuffer(acceptedWhileHeld(48'000, true));
}

// While the buffer is full, a segment waits for the next piece, after the samples before it
TEST(RecordingWriterSegmentWaitsForAPiece)
{
	FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart());
	CHECK(UpdateWriterUntil(writer, [&] { return disk->openCount == 1; }));
	disk->isHeld = true;
	int block = 0;
	while (writer.Write(test::MakeCi16Samples(block * 1000, 1000)))
		++block;
	const int blocksBefore = block;
	modules::RecordingStart start = MakeWriterStart();
	start.skippedSamples = 500;
	writer.BeginSegment(start);
	start.skippedSamples = 200;
	start.time = kWriterTestTime + 2s;
	writer.BeginSegment(start);
	// The current piece still has room, but its samples come before the segment
	CHECK(!writer.Write(test::MakeCi16Samples(0, 10)));

	disk->isHeld = false;
	while (!writer.Write(test::MakeCi16Samples(block * 1000, 1000)))
		std::this_thread::sleep_for(1ms);
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));

	std::vector<std::byte> expected = test::MakeCi16Samples(0, blocksBefore * 1000);
	std::ranges::copy(test::MakeCi16Samples(block * 1000, 1000), std::back_inserter(expected));
	CHECK(disk->bytes == expected);
	CHECK_EQUAL(disk->captures.size(), 2u);
	CHECK_EQUAL(disk->captures[1].firstSample, uint64_t(blocksBefore) * 1000);
	CHECK(disk->captures[1].globalIndex == uint64_t(blocksBefore) * 1000 + 700);
	CHECK(disk->captures[1].time == kWriterTestTime + 2s);
}

TEST(RecordingWriterLosesWholeBlocksWhileTheDiskIsSlow)
{
	FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart());
	// By then the disk thread has made the buffer for the file
	CHECK(UpdateWriterUntil(writer, [&] { return disk->openCount == 1; }));
	disk->isHeld = true;

	int block = 0;
	std::vector<std::byte> expected;
	while (writer.Write(test::MakeCi16Samples(block * 1000, 1000)))
	{
		std::ranges::copy(test::MakeCi16Samples(block * 1000, 1000), std::back_inserter(expected));
		++block;
	}
	// 4 s at 4 MB/s
	CHECK(expected.size() >= 16'000'000);
	CHECK(expected.size() < 17'000'000);
	CHECK(!writer.Write(test::MakeCi16Samples(0, 1000)));
	writer.Update();
	CHECK(writer.Status().state == State::Recording);
	CHECK_EQUAL(writer.Status().lostSamples, 2000u);
	CHECK_EQUAL(writer.Health().gaps, 1u);
	CHECK_NEAR(writer.Health().longestGap, 2000 / 1e6, 1e-12);
	CHECK_NEAR(writer.Health().lostSeconds, 2000 / 1e6, 1e-12);

	// Once the disk catches up, whole blocks are taken again
	disk->isHeld = false;
	++block;
	while (!writer.Write(test::MakeCi16Samples(block * 1000, 1000)))
	{
		std::this_thread::sleep_for(1ms);
		++block;
	}
	std::ranges::copy(test::MakeCi16Samples(block * 1000, 1000), std::back_inserter(expected));
	disk->isHeld = true;
	++block;
	while (writer.Write(test::MakeCi16Samples(block * 1000, 1000)))
	{
		std::ranges::copy(test::MakeCi16Samples(block * 1000, 1000), std::back_inserter(expected));
		++block;
	}
	writer.Update();
	CHECK_EQUAL(writer.Health().gaps, 2u);
	CHECK(writer.Health().fill > 0.95f);

	disk->isHeld = false;
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK(disk->bytes == expected);
}

TEST(RecordingWriterStopsWhenTheFolderCantBeMade)
{
	const test::TemporaryFolder folder;
	folder.Write("file", "");
	modules::RecordingWriter writer("Disk");
	writer.SetTarget({.folder = folder.Path() / "file", .namePattern = "x"});
	writer.BeginFile(MakeWriterStart());
	CHECK(UpdateWriterUntilState(writer, State::Failed));
	CHECK_EQUAL(writer.Status().error.View(), "Can't create the folder, stopped");
	CHECK(!writer.Write(test::MakeCi16Samples(0, 10)));
	writer.Update();
	CHECK_EQUAL(writer.Status().lostSamples, 0u);

	// It stays so after the end of the file, until the next one begins
	writer.EndFile();
	writer.Update();
	CHECK(writer.Status().state == State::Failed);
	writer.SetTarget({.folder = folder.Path(), .namePattern = "x"});
	writer.BeginFile(MakeWriterStart());
	writer.Update();
	CHECK(writer.Status().state == State::Recording);
	CHECK(writer.Status().error.IsEmpty());
	CHECK(writer.Write(test::MakeCi16Samples(0, 10)));
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(std::filesystem::file_size(folder.Path() / "x.sigmf-data"), 40u);
}

TEST(RecordingWriterStopsWhenTheDiskIsFull)
{
	FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart());
	CHECK(UpdateWriterUntil(writer, [&] { return disk->openCount == 1; }));
	{
		const std::scoped_lock lock(disk->mutex);
		disk->writeError = "Disk full";
	}
	// The pieces fill up until the error is known, and only then is everything refused
	for (int block = 0; block < 100 && writer.Write(test::MakeCi16Samples(0, 16384)); ++block)
		writer.Update();
	CHECK(UpdateWriterUntilState(writer, State::Failed));
	CHECK_EQUAL(writer.Status().error.View(), "Disk full, stopped");
	CHECK(!writer.Write(test::MakeCi16Samples(0, 10)));
	CHECK_EQUAL(disk->finishCount, 1);
	writer.EndFile();
	CHECK(UpdateWriterUntil(writer, [&] { return writer.Status().bytesWaiting == 0; }));
	CHECK(writer.Status().state == State::Failed);
	CHECK_EQUAL(disk->finishCount, 1);
}

TEST(RecordingWriterKeepsTheWavHeaderUpToDate)
{
	const test::TemporaryFolder folder;
	modules::RecordingWriter writer("Disk");
	writer.SetTarget({.format = io::FileFormat::Wav, .folder = folder.Path(), .namePattern = "audio"});
	writer.BeginFile(MakeWriterStart(48'000));
	CHECK(writer.Write(test::MakeCi16Samples(0, 24'000)));
	// A piece goes to the disk thread when it is full
	CHECK(writer.Write(test::MakeCi16Samples(24'000, 16'384)));
	const auto headerDataBytes = [&]
	{
		const std::vector<std::byte> bytes = ReadWriterTestFile(folder.Path() / "audio.wav");
		return bytes.size() < 80 ? 0u : uint32_t(bytes[76]) | uint32_t(bytes[77]) << 8 | uint32_t(bytes[78]) << 16
			| uint32_t(bytes[79]) << 24;
	};
	// Without a crash, a second is the longest that the header can lag behind
	CHECK(UpdateWriterUntil(writer, [&] { return headerDataBytes() >= 131'072; }));
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(headerDataBytes(), 40'384u * 4);
}

TEST(RecordingWriterCloseFinishesTheOpenFile)
{
	const test::TemporaryFolder folder;
	modules::RecordingWriter writer("Disk");
	writer.SetTarget({.folder = folder.Path(), .namePattern = "x"});
	writer.BeginFile(MakeWriterStart());
	CHECK(writer.Write(test::MakeCi16Samples(0, 1000)));
	writer.Close();
	CHECK(UpdateWriterUntil(writer, [&] { return writer.IsClosed(); }));
	CHECK(ReadWriterTestFile(folder.Path() / "x.sigmf-data") == test::MakeCi16Samples(0, 1000));
}

TEST(RecordingWriterNeverAllocatesForTheProcessingThread)
{
	FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", OpenFakeRecordingFile);
	const std::vector<std::byte> block = test::MakeCi16Samples(0, 1000);
	for (int file = 0; file < 3; ++file)
	{
		const uint64_t before = test::AllocationCount();
		writer.BeginFile(MakeWriterStart());
		for (int i = 0; i < 1000; ++i)
		{
			static_cast<void>(writer.Write(block));
			if (i % 100 == 0)
				writer.BeginSegment(MakeWriterStart());
		}
		writer.EndFile();
		CHECK_EQUAL(test::AllocationCount() - before, 0u);
		CHECK(UpdateWriterUntilState(writer, State::Off));
	}
}
