// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/BasebandReader.hpp"
#include "io/WavWriter.hpp"
#include "modules/RecordingWriter.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Ci16Samples.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/UpdateUntil.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>

using namespace std::chrono_literals;
using State = modules::RecordingStatus::State;

static const std::chrono::system_clock::time_point kWriterTestTime =
	std::chrono::sys_days(std::chrono::year_month_day(2026y, std::chrono::December, 13d)) + 8h;

static bool UpdateWriterUntilState(modules::RecordingWriter& writer, State state)
{
	return test::UpdateUntil(writer, [&] { return writer.Status().state == state; });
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

static std::vector<modules::RecordingMacro> MakeWriterMacros(std::string label)
{
	std::vector<modules::RecordingMacro> macros = modules::CommonRecordingMacros();
	macros.push_back(modules::MakeTextMacro("label", "", std::move(label)));
	return macros;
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
		.folderPattern = folder.Path() / "Recordings",
		.namePattern = "{label}_{freq}_{foo}",
		.macros = MakeWriterMacros("Radio 1"),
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
	CHECK_EQUAL(status.fileName.View(), "Radio 1_100 MHz_{foo}.sigmf-data");
	CHECK_EQUAL(status.bytes, 16'000u);
	CHECK_NEAR(status.seconds, 0.004, 1e-9);
	CHECK_EQUAL(status.bytesWaiting, 0u);
	CHECK_EQUAL(status.lostSamples, 0u);
	CHECK(status.error.IsEmpty());

	auto reader = io::BasebandReader::Open(folder.Path() / "Recordings" / "Radio 1_100 MHz_{foo}.sigmf-meta");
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

// By the time of the first sample, not by the clock
TEST(RecordingWriterSortsRecordingsIntoFolders)
{
	const test::TemporaryFolder folder;
	modules::RecordingWriter writer("Disk");
	const std::chrono::sys_days newYear = std::chrono::year_month_day(2027y, std::chrono::January, 1d);
	for (const auto time : {newYear - 1s, newYear + 0s})
	{
		writer.SetTarget({
			.format = io::FileFormat::SigMf,
			.folderPattern = folder.Path() / "{year}-{month}" / "{day}",
			.namePattern = "{time}",
			.macros = MakeWriterMacros(""),
		});
		modules::RecordingStart start = MakeWriterStart();
		start.time = time;
		writer.BeginFile(start);
		CHECK(writer.Write(test::MakeCi16Samples(0, 1000)));
		writer.EndFile();
		CHECK(UpdateWriterUntilState(writer, State::Off));
		CHECK(writer.Status().error.IsEmpty());
	}
	CHECK(std::filesystem::exists(folder.Path() / "2026-12" / "31" / "23-59-59 UTC.sigmf-data"));
	CHECK(std::filesystem::exists(folder.Path() / "2027-01" / "01" / "00-00-00 UTC.sigmf-data"));
}

TEST(RecordingWriterFinishesWhileTheDiskIsBehind)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart());
	CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == 1; }));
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
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	// Before a piece is full: at a high rate, the few pieces that always exist last only a moment
	const auto begin = std::chrono::steady_clock::now();
	writer.BeginFile(MakeWriterStart());
	CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == 1; }));
	CHECK(std::chrono::steady_clock::now() - begin < 500ms);

	CHECK(writer.Write(test::MakeCi16Samples(0, 100)));
	writer.BeginSegment(MakeWriterStart());
	const auto segment = std::chrono::steady_clock::now();
	CHECK(test::UpdateUntil(writer, [&]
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
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	const auto acceptedWhileHeld = [&](double sampleRate, bool isHeld)
	{
		writer.BeginFile(MakeWriterStart(sampleRate));
		const int fileNumber = disk->openCount + 1;
		CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == fileNumber; }));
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

// On a disk that takes long to open a file, REC can be pressed and released again before the disk thread gets there
TEST(RecordingWriterKeepsNothingOfAFileThatHasEnded)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	const auto pressTwice = [&](double sampleRate)
	{
		const int fileNumber = disk->openCount + 1;
		disk->isOpeningHeld = true;
		writer.BeginFile(MakeWriterStart(sampleRate));
		CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == fileNumber; }));
		writer.EndFile();
		writer.BeginFile(MakeWriterStart(sampleRate));
		writer.EndFile();
		disk->isOpeningHeld = false;
		CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == fileNumber + 1; }));
		CHECK(UpdateWriterUntilState(writer, State::Off));
	};
	const auto bufferedSeconds = [&](double sampleRate)
	{
		const int fileNumber = disk->openCount + 1;
		writer.BeginFile(MakeWriterStart(sampleRate));
		CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == fileNumber; }));
		disk->isHeld = true;
		size_t accepted = 0;
		while (writer.Write(test::MakeCi16Samples(0, 1000)))
			accepted += 4000;
		disk->isHeld = false;
		writer.EndFile();
		CHECK(UpdateWriterUntilState(writer, State::Off));
		return double(accepted) / 4 / sampleRate;
	};
	// Many large pieces would be left, or small ones in place of larger ones
	pressTwice(1e6);
	const double seconds = bufferedSeconds(48'000);
	CHECK(seconds >= 4 && seconds < 6);
	pressTwice(48'000);
	CHECK(bufferedSeconds(4e6) >= 4);
}

// A file can begin while the disk thread still has samples of the last one
TEST(RecordingWriterBufferIsNotThatOfTheLastFile)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart(48'000));
	CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == 1; }));
	disk->isHeld = true;
	while (writer.Write(test::MakeCi16Samples(0, 1000)))
		continue;
	writer.EndFile();
	writer.BeginFile(MakeWriterStart(1e6));
	disk->isHeld = false;
	// No piece was free, so the disk thread hears of the new file with the first piece of its samples
	CHECK(test::UpdateUntil(writer, [&]
	{
		static_cast<void>(writer.Write(test::MakeCi16Samples(0, 10'000)));
		return disk->openCount == 2;
	}));
	disk->isHeld = true;
	while (writer.Write(test::MakeCi16Samples(0, 1000)))
		continue;
	writer.Update();
	CHECK(writer.Status().bytesWaiting >= 16'000'000);
	disk->isHeld = false;
}

// The whole span of a fast SDR: each block of 1 MB takes 13 ms, which may be less than the disk thread needs to begin
TEST(RecordingWriterHasRoomForTheFirstBlocks)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile, size_t{8} << 20);
	const std::vector<std::byte> block = test::MakeCi16Samples(0, 1 << 18);
	writer.BeginFile(MakeWriterStart(20e6));
	for (int i = 0; i < 6; ++i)
		CHECK(writer.Write(block));
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(writer.Status().lostSamples, 0u);
	CHECK_EQUAL(disk->bytes.size(), 6 * block.size());

	// At a low rate, the same pieces go to the disk long before they are full
	writer.BeginFile(MakeWriterStart(48'000));
	CHECK(writer.Write(test::MakeCi16Samples(0, 20'000)));
	CHECK(test::UpdateUntil(writer, [&] { return writer.Status().bytes == 65'536u; }));
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(writer.Status().bytes, 80'000u);

	// So they count for less in the buffer, which can be filled to the end at any rate
	for (const double sampleRate : {2e6, 48e3})
	{
		const int fileNumber = disk->openCount + 1;
		writer.BeginFile(MakeWriterStart(sampleRate));
		CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == fileNumber; }));
		disk->isHeld = true;
		size_t accepted = 0;
		while (writer.Write(test::MakeCi16Samples(0, 1000)))
			accepted += 4000;
		const double seconds = double(accepted) / 4 / sampleRate;
		CHECK(seconds >= 4 && seconds < 5.5);
		writer.Update();
		CHECK(writer.Health().fill > 0.9f);
		disk->isHeld = false;
		writer.EndFile();
		CHECK(UpdateWriterUntilState(writer, State::Off));
	}
}

// While the buffer is full, a segment waits for the next piece, after the samples before it
TEST(RecordingWriterSegmentWaitsForAPiece)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart());
	CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == 1; }));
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
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart());
	// By then the disk thread has made the buffer for the file
	CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == 1; }));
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

// "Dropped" in the status bar counts since the source was started, over however many files
TEST(RecordingWriterAddsUpTheLossesOfARun)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	const std::vector<std::byte> block = test::MakeCi16Samples(0, 1000);
	// A file in which so many blocks in a row are lost
	const auto loseBlocks = [&](uint32_t runId, double sampleRate, int count)
	{
		writer.Update(runId);
		const int fileNumber = disk->openCount + 1;
		writer.BeginFile(MakeWriterStart(sampleRate));
		while (disk->openCount != fileNumber)
			std::this_thread::sleep_for(1ms);
		disk->isHeld = true;
		while (writer.Write(block))
			continue;
		for (int i = 1; i < count; ++i)
			CHECK(!writer.Write(block));
		disk->isHeld = false;
		writer.EndFile();
		do
		{
			std::this_thread::sleep_for(1ms);
			writer.Update(runId);
		}
		while (writer.Status().state != State::Off);
	};
	loseBlocks(7, 100e3, 3);
	CHECK_EQUAL(writer.Health().gaps, 1u);
	CHECK_NEAR(writer.Health().lostSeconds, 0.03, 1e-9);
	loseBlocks(7, 50e3, 1);
	CHECK_EQUAL(writer.Health().gaps, 2u);
	CHECK_NEAR(writer.Health().lostSeconds, 0.05, 1e-9);
	CHECK_NEAR(writer.Health().longestGap, 0.03, 1e-9);
	CHECK_EQUAL(writer.Status().lostSamples, 1000u);

	// The next run begins without any, whether something is recorded or not
	writer.Update(8);
	CHECK_EQUAL(writer.Health().gaps, 0u);
	CHECK_EQUAL(writer.Health().lostSeconds, 0.0);
	CHECK_EQUAL(writer.Health().longestGap, 0.0);
	loseBlocks(8, 100e3, 2);
	CHECK_EQUAL(writer.Health().gaps, 1u);
	CHECK_NEAR(writer.Health().lostSeconds, 0.02, 1e-9);
	CHECK_NEAR(writer.Health().longestGap, 0.02, 1e-9);

	// A gap ends with its file, even if the next one begins with a loss too
	writer.Update(9);
	disk->isHeld = true;
	for (int file = 0; file < 2; ++file)
	{
		writer.BeginFile(MakeWriterStart(100e3));
		while (writer.Write(block))
			continue;
	}
	writer.Update(9);
	CHECK_EQUAL(writer.Health().gaps, 2u);
	CHECK_NEAR(writer.Health().lostSeconds, 0.02, 1e-9);
	CHECK_NEAR(writer.Health().longestGap, 0.01, 1e-9);
	disk->isHeld = false;
}

// The dialog that waits for it while the app quits shows how it gets on
TEST(RecordingWriterReportsWhileTheDiskCatchesUp)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	disk->isOpeningHeld = true;
	writer.BeginFile(MakeWriterStart());
	CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == 1; }));
	size_t accepted = 0;
	while (writer.Write(test::MakeCi16Samples(0, 1000)))
		accepted += 4000;
	writer.Update();
	// The disk doesn't even have the file yet
	CHECK(writer.Status().state == State::Recording);
	CHECK(writer.Health().fill > 0.95f);
	CHECK_NEAR(writer.Health().longestGap, 1000 / 1e6, 1e-12);

	// About 1.3 s for all of it
	disk->writeTime = 20ms;
	disk->isOpeningHeld = false;
	writer.EndFile();
	uint64_t waiting = accepted;
	int progressCount = 0;
	CHECK(test::UpdateUntil(writer, [&]
	{
		const uint64_t previous = std::exchange(waiting, writer.Status().bytesWaiting);
		CHECK(waiting <= previous);
		if (waiting < previous && waiting > 0)
			++progressCount;
		// A crash now would lose only the last second
		return waiting > 0 && writer.Status().seconds > 0 && disk->flushCount > 0;
	}));
	CHECK(progressCount > 10);
	disk->writeTime = 0ms;
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(disk->bytes.size(), accepted);
}

// Such as a file from another program, played and recorded again
TEST(RecordingWriterKnowsNoTimeWithoutOne)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	writer.SetTarget({.folderPattern = "{year}", .namePattern = "{date}", .macros = MakeWriterMacros("")});
	modules::RecordingStart start = MakeWriterStart();
	start.time = {};
	writer.BeginFile(start);
	static_cast<void>(writer.Write(test::MakeCi16Samples(0, 1000)));
	writer.BeginSegment(start);
	static_cast<void>(writer.Write(test::MakeCi16Samples(0, 1000)));
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(disk->captures.size(), 2u);
	CHECK(!disk->captures[0].time);
	CHECK(!disk->captures[1].time);
	// The name has that of the recording instead
	CHECK(!disk->spec.name.starts_with("1970"));
	CHECK(disk->spec.name.starts_with("20"));
	CHECK(disk->spec.name.starts_with(disk->spec.folder.string()));
}

TEST(RecordingWriterStopsWhenTheFolderCantBeMade)
{
	const test::TemporaryFolder folder;
	folder.Write("file", "");
	modules::RecordingWriter writer("Disk");
	writer.SetTarget({.folderPattern = folder.Path() / "file", .namePattern = "x"});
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
	writer.SetTarget({.folderPattern = folder.Path(), .namePattern = "x"});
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
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	writer.BeginFile(MakeWriterStart());
	CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == 1; }));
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
	CHECK(test::UpdateUntil(writer, [&] { return writer.Status().bytesWaiting == 0; }));
	CHECK(writer.Status().state == State::Failed);
	CHECK_EQUAL(disk->finishCount, 1);
}

TEST(RecordingWriterKeepsTheWavHeaderUpToDate)
{
	const test::TemporaryFolder folder;
	modules::RecordingWriter writer("Disk");
	writer.SetTarget({.format = io::FileFormat::Wav, .folderPattern = folder.Path(), .namePattern = "audio"});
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
	CHECK(test::UpdateUntil(writer, [&] { return headerDataBytes() >= 131'072; }));
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(headerDataBytes(), 40'384u * 4);
}

// The frames of a satellite, of which each counts as a sample: 1024 bytes, 427.25 times a second
static modules::RecordingStart MakeFrameStart()
{
	return {.sampleRate = 427.25, .frameBytes = 1024, .centerFrequency = 1701.3e6, .time = kWriterTestTime};
}

TEST(RecordingWriterCountsFrames)
{
	const test::TemporaryFolder folder;
	modules::RecordingWriter writer("Disk");
	writer.SetTarget({
		.format = io::FileFormat::Cadu,
		.folderPattern = folder.Path(),
		.namePattern = "{date} {time} {label} {freq}",
		.macros = MakeWriterMacros("MetOp AHRPT"),
	});
	writer.BeginFile(MakeFrameStart());
	const std::vector<std::byte> frames = test::MakeCi16Samples(0, 1709 * 256);
	for (size_t frame = 0; frame < 1709; ++frame)
		CHECK(writer.Write(std::span(frames).subspan(frame * 1024, 1024)));
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(writer.Status().seconds, 4.0);
	CHECK_EQUAL(writer.Status().bytes, frames.size());
	CHECK_EQUAL(writer.Status().fileName.View(), "2026-12-13 08-00-00 UTC MetOp AHRPT 1701.3 MHz.cadu");
	CHECK(ReadWriterTestFile(folder.Path() / writer.Status().fileName.View()) == frames);
}

TEST(RecordingWriterBuffersAndLosesWholeFrames)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
	writer.BeginFile(MakeFrameStart());
	CHECK(test::UpdateUntil(writer, [&] { return disk->openCount == 1; }));
	CHECK_EQUAL(disk->spec.frameBytes, 1024);
	CHECK_EQUAL(disk->spec.sampleRate, 427.25);
	disk->isHeld = true;
	const std::vector<std::byte> frame = test::MakeCi16Samples(0, 256);
	int accepted = 0;
	while (writer.Write(frame))
		++accepted;
	CHECK(accepted / 427.25 >= 4 && accepted / 427.25 < 5.5);
	CHECK(!writer.Write(frame));
	writer.Update();
	CHECK_EQUAL(writer.Status().lostSamples, 2u);
	CHECK_EQUAL(writer.Health().gaps, 1u);
	CHECK(std::abs(writer.Health().lostSeconds - 2 / 427.25) < 1e-9);
	disk->isHeld = false;
	writer.EndFile();
	CHECK(UpdateWriterUntilState(writer, State::Off));
	CHECK_EQUAL(disk->bytes.size(), size_t(accepted) * 1024);
}

TEST(RecordingWriterCloseFinishesTheOpenFile)
{
	const test::TemporaryFolder folder;
	modules::RecordingWriter writer("Disk");
	writer.SetTarget({.folderPattern = folder.Path(), .namePattern = "x"});
	writer.BeginFile(MakeWriterStart());
	CHECK(writer.Write(test::MakeCi16Samples(0, 1000)));
	writer.Close();
	CHECK(test::UpdateUntil(writer, [&] { return writer.IsClosed(); }));
	CHECK(ReadWriterTestFile(folder.Path() / "x.sigmf-data") == test::MakeCi16Samples(0, 1000));
}

TEST(RecordingWriterNeverAllocatesForTheProcessingThread)
{
	test::FakeRecordingDiskScope disk;
	modules::RecordingWriter writer("Disk", test::OpenFakeRecordingFile);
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
