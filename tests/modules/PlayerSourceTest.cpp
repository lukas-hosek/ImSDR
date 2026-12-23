// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/PlayerSource.hpp"
#include "support/StreamCollector.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/UpdateUntil.hpp"

#include <complex>
#include <cstring>
#include <format>
#include <functional>
#include <span>

using namespace std::chrono_literals;
using dsp::RunEnd;
using modules::IqStreamKind;
using modules::PlayerSettings;
using modules::PlayerSource;
using modules::SourceState;
using test::StreamCollector;

constexpr int kSampleRate = 200'000;
constexpr int kFileSamples = 30'000; // 0.15 s

// Sample number n has the content n, so that its origin is known
static std::filesystem::path WriteNumberedFile(const test::TemporaryFolder& folder, int sampleCount = kFileSamples)
{
	std::string data;
	for (int32_t i = 0; i < sampleCount; ++i)
		data.append(reinterpret_cast<const char*>(&i), sizeof(i));
	folder.Write("numbers.sigmf-data", data);
	return folder.Write("numbers.sigmf-meta", std::format(R"({{
		"global": {{"core:datatype": "ci16_le", "core:sample_rate": {}, "core:description": "Test"}},
		"captures": [
			{{"core:sample_start": 0, "core:frequency": 98e6, "core:datetime": "2026-01-01T00:00:00Z"}},
			{{"core:sample_start": 20000, "core:frequency": 99e6, "core:datetime": "2026-01-01T01:00:00Z"}}
		]}})", kSampleRate));
}

static std::vector<int32_t> Numbers(const StreamCollector::Run& run)
{
	std::vector<int32_t> numbers(run.bytes.size() / sizeof(int32_t));
	std::memcpy(numbers.data(), run.bytes.data(), run.bytes.size());
	return numbers;
}

static void UpdateUntil(PlayerSource& player, const std::function<bool()>& isDone)
{
	CHECK(test::UpdateUntil(player, isDone));
}

static void CloseAndWait(PlayerSource& player)
{
	player.Close();
	UpdateUntil(player, [&player] { return player.IsClosed(); });
}

static bool IsStopped(const PlayerSource& player)
{
	return player.GetStatus().state == SourceState::Stopped;
}

TEST(PlayerDeliversTheWholeFileInRealTime)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	CHECK(player.GetStatus().state == SourceState::Unavailable);
	player.SetSettings({.file = WriteNumberedFile(folder), .loop = false});
	CHECK(IsStopped(player));
	CHECK_EQUAL(player.CenterFrequency(), 98e6);
	CHECK_EQUAL(player.SampleRate(), kSampleRate);
	CHECK_EQUAL(player.Duration(), 0.15);

	StreamCollector record(player.RecordStream());
	StreamCollector dsp(player.DspStream());
	const auto start = std::chrono::steady_clock::now();
	player.Start();
	CHECK(player.GetStatus().state == SourceState::Running);
	UpdateUntil(player, [&player] { return IsStopped(player); });
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	CHECK(seconds >= 0.149);
	CHECK(seconds < 0.4);
	CHECK_NEAR(player.Position(), 0.15, 1e-9);
	record.Close();
	dsp.Close();

	CHECK_EQUAL(record.Runs().size(), 1u);
	const StreamCollector::Run raw = record.Runs()[0];
	CHECK(raw.stream.format == dsp::SampleFormat::Ci16);
	CHECK(raw.ends == std::vector{RunEnd::Stopped});
	const std::vector<int32_t> numbers = Numbers(raw);
	CHECK_EQUAL(numbers.size(), size_t(kFileSamples));
	bool isComplete = true;
	for (size_t i = 0; i < numbers.size(); ++i)
		isComplete &= numbers[i] == static_cast<int32_t>(i);
	CHECK(isComplete);

	const StreamCollector::Run converted = dsp.Runs()[0];
	CHECK(converted.stream.format == dsp::SampleFormat::Cf32);
	CHECK_EQUAL(converted.SampleCount(), uint64_t(kFileSamples));
	std::complex<float> sample;
	std::memcpy(&sample, &converted.bytes[8 * 1000], 8);
	CHECK(sample == std::complex<float>(1000 / 32768.0f, 0));

	// The next start begins at the beginning of the file
	player.Start();
	CHECK_EQUAL(player.Position(), 0.15);
	UpdateUntil(player, [&player] { return player.Position() > 0 && player.Position() < 0.1; });
	CloseAndWait(player);
}

TEST(LoopedFileIsOneContinuousSignal)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	player.SetSettings({.file = WriteNumberedFile(folder), .loop = true});
	StreamCollector record(player.RecordStream());
	player.Start();
	UpdateUntil(player, [&record] { return record.TotalSamples() > 2 * kFileSamples + 5000; });
	CloseAndWait(player);
	record.Close();

	const StreamCollector::Run run = record.Runs()[0];
	const std::vector<int32_t> numbers = Numbers(run);
	bool isContinuous = true;
	for (size_t i = 0; i < numbers.size(); ++i)
		isContinuous &= numbers[i] == static_cast<int32_t>(i % kFileSamples);
	CHECK(isContinuous);
	CHECK_EQUAL(run.lostSamples, 0u);
	uint64_t sampleCount = 0;
	for (size_t i = 0; i < run.blocks.size(); ++i)
	{
		CHECK_EQUAL(run.blocks[i].firstSample, sampleCount);
		CHECK(!run.blocks[i].jumped);
		CHECK_EQUAL(run.blocks[i].centerFrequency, 98e6);
		sampleCount += static_cast<uint64_t>(run.blockLengths[i]);
	}
}

TEST(JumpIsMarkedAndKeepsTheCount)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	player.SetSettings({.file = WriteNumberedFile(folder), .loop = false});
	StreamCollector record(player.RecordStream());
	StreamCollector dsp(player.DspStream());
	player.Start();
	UpdateUntil(player, [&record] { return record.TotalSamples() > 0; });
	player.Seek(0.125);
	CHECK_EQUAL(player.Position(), 0.125);
	UpdateUntil(player, [&player] { return IsStopped(player); });
	CloseAndWait(player);
	record.Close();
	dsp.Close();

	for (const StreamCollector::Run& run : {record.Runs()[0], dsp.Runs()[0]})
	{
		int jumpCount = 0;
		uint64_t sampleCount = 0;
		for (size_t i = 0; i < run.blocks.size(); ++i)
		{
			const dsp::BlockInfo& block = run.blocks[i];
			CHECK_EQUAL(block.firstSample, sampleCount);
			sampleCount += static_cast<uint64_t>(run.blockLengths[i]);
			if (!block.jumped)
				continue;
			++jumpCount;
			// The time follows the second capture: 5000 samples after its start
			CHECK(block.time == std::chrono::sys_days(std::chrono::January / 1 / 2026) + 1h + 25ms);
		}
		CHECK_EQUAL(jumpCount, 1);
	}
	const std::vector<int32_t> numbers = Numbers(record.Runs()[0]);
	CHECK_EQUAL(numbers.back(), kFileSamples - 1);
	CHECK(std::ranges::count(numbers, 25'000) == 1);
	CHECK(std::ranges::count(numbers, 24'999) == 0);
}

TEST(StopKeepsThePosition)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	player.SetSettings({.file = WriteNumberedFile(folder), .loop = false});
	StreamCollector record(player.RecordStream());
	player.Start();
	UpdateUntil(player, [&record] { return record.TotalSamples() > 5000; });
	player.Stop();
	UpdateUntil(player, [&player] { return IsStopped(player); });
	const double position = player.Position();
	player.Start();
	UpdateUntil(player, [&player] { return IsStopped(player); });

	// Moved while it is stopped
	player.Seek(0.1);
	CHECK_EQUAL(player.Position(), 0.1);
	player.Start();
	UpdateUntil(player, [&player] { return IsStopped(player); });
	CloseAndWait(player);
	record.Close();

	CHECK_EQUAL(record.Runs().size(), 3u);
	const std::vector<int32_t> first = Numbers(record.Runs()[0]);
	const std::vector<int32_t> second = Numbers(record.Runs()[1]);
	CHECK_EQUAL(position, static_cast<double>(first.size()) / kSampleRate);
	CHECK_EQUAL(second.front(), first.back() + 1);
	CHECK_EQUAL(second.back(), kFileSamples - 1);
	CHECK_EQUAL(Numbers(record.Runs()[2]).front(), 20'000);
	CHECK(!record.Runs()[2].blocks[0].jumped);
}

TEST(DecimationRestartsTheRunWhereItWas)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	PlayerSettings settings = {.file = WriteNumberedFile(folder), .loop = false};
	player.SetSettings(settings);
	StreamCollector record(player.RecordStream());
	StreamCollector dsp(player.DspStream());
	player.Start();
	UpdateUntil(player, [&dsp] { return dsp.TotalSamples() > 5000; });
	settings.decimation = 4;
	player.SetSettings(settings);
	CHECK_EQUAL(player.SampleRate(), kSampleRate / 4.0);
	UpdateUntil(player, [&player] { return IsStopped(player); });
	CloseAndWait(player);
	record.Close();
	dsp.Close();

	CHECK_EQUAL(record.Runs().size(), 2u);
	const StreamCollector::Run before = record.Runs()[0];
	const StreamCollector::Run after = record.Runs()[1];
	CHECK(before.ends == std::vector{RunEnd::Restarting});
	CHECK(after.ends == std::vector{RunEnd::Stopped});
	CHECK(after.stream.format == dsp::SampleFormat::Cf32);
	CHECK_EQUAL(after.stream.decimation, 4);
	CHECK_EQUAL(after.stream.sampleRate, kSampleRate / 4.0);
	CHECK_EQUAL(after.stream.effectiveBits, 13.0f);
	// Nothing is missing between the two runs
	CHECK_EQUAL(before.SampleCount() + 4 * after.SampleCount(), uint64_t(kFileSamples));
	// Both streams carry the same blocks
	CHECK(dsp.Runs()[1].bytes == after.bytes);
}

TEST(PlayerReadsTheFileAsTheUserSays)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = WriteNumberedFile(folder);
	PlayerSource player;
	PlayerSettings settings = {.file = path, .loop = false};
	player.SetSettings(settings);
	CHECK(player.Metadata()->origin == io::MetadataOrigin::Metadata);
	CHECK((player.Values() == modules::FileValues{dsp::SampleFormat::Ci16, double(kSampleRate), 98e6}));
	settings.editedValues = {dsp::SampleFormat::Ci8, 100e3, 145e6};
	player.SetSettings(settings);
	CHECK_EQUAL(player.CenterFrequency(), 145e6);
	CHECK_EQUAL(player.SampleRate(), 100e3);
	// Twice as many samples at half the rate
	CHECK_EQUAL(player.Duration(), 0.6);
	CHECK(player.Metadata()->origin == io::MetadataOrigin::Edited);
	CHECK(player.Metadata()->format == dsp::SampleFormat::Ci8);
	CHECK_EQUAL(player.Metadata()->description, "Test");

	StreamCollector record(player.RecordStream());
	player.Start();
	UpdateUntil(player, [&record] { return record.TotalSamples() > 1000; });
	player.Stop();
	UpdateUntil(player, [&player] { return IsStopped(player); });
	settings.editedValues->sampleRate = 0;
	player.SetSettings(settings);
	CHECK_EQUAL(player.SampleRate(), io::kLowestSampleRate);
	settings.editedValues->sampleRate = 1e3;
	player.SetSettings(settings);
	// A larger kind of sample makes the file shorter than where it stood
	player.Seek(50);
	settings.editedValues->format = dsp::SampleFormat::Cf32;
	player.SetSettings(settings);
	CHECK_EQUAL(player.Duration(), 15.0);
	CHECK_EQUAL(player.Position(), 15.0);

	// Locked, they stay
	player.SetLock("Baseband");
	player.SetSettings({.file = path, .loop = false});
	CHECK_EQUAL(player.CenterFrequency(), 145e6);
	player.SetLock("");
	// Another file, or the same once more, forgets them
	player.OpenFile(path);
	CHECK(!player.Settings().editedValues);
	CHECK(player.Metadata()->origin == io::MetadataOrigin::Metadata);
	CHECK_EQUAL(player.CenterFrequency(), 98e6);
	// And so do settings without them
	settings.editedValues = {dsp::SampleFormat::Ci8, 100e3, 145e6};
	player.SetSettings(settings);
	settings.editedValues.reset();
	player.SetSettings(settings);
	CHECK((player.Values() == modules::FileValues{dsp::SampleFormat::Ci16, double(kSampleRate), 98e6}));
	CloseAndWait(player);
	record.Close();
	const StreamCollector::Run run = record.Runs()[0];
	CHECK(run.stream.format == dsp::SampleFormat::Ci8);
	CHECK_EQUAL(run.stream.sampleRate, 100e3);
	CHECK_EQUAL(run.blocks[0].centerFrequency, 145e6);
}

TEST(PlayerPlaysARawFileOfSatDump)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path numbers = WriteNumberedFile(folder).replace_extension(".sigmf-data");
	const std::filesystem::path path = folder.Path() / "2026-04-18_08-42-10_200000SPS_1701300000Hz.cs16";
	std::filesystem::rename(numbers, path);
	PlayerSource player;
	player.SetSettings({.file = path, .loop = false});
	CHECK(IsStopped(player));
	CHECK(player.GetStatus().error.IsEmpty());
	// The day depends on the time zone
	CHECK(player.GetStatus().device.View().starts_with("File · recorded 2026-04-1"));
	CHECK(player.Metadata()->origin == io::MetadataOrigin::FileName);
	CHECK_EQUAL(player.Duration(), 0.15);

	StreamCollector record(player.RecordStream());
	player.Start();
	UpdateUntil(player, [&player] { return IsStopped(player); });
	CloseAndWait(player);
	record.Close();
	const StreamCollector::Run run = record.Runs()[0];
	CHECK(run.stream.format == dsp::SampleFormat::Ci16);
	CHECK_EQUAL(run.stream.sampleRate, double(kSampleRate));
	const std::vector<int32_t> samples = Numbers(run);
	CHECK_EQUAL(samples.size(), size_t(kFileSamples));
	CHECK_EQUAL(samples.back(), kFileSamples - 1);
	const auto start = std::chrono::sys_days(std::chrono::April / 18 / 2026) + 8h + 42min + 10s;
	for (const dsp::BlockInfo& block : run.blocks)
	{
		CHECK_EQUAL(block.centerFrequency, 1701.3e6);
		CHECK(block.time == start + std::chrono::microseconds(5 * block.firstSample));
	}
}

TEST(GuessedValuesCanBeEditedWhilePlaying)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Write("pass.cs8", std::string(4'000'000, '\x10'));
	PlayerSource player;
	player.OpenFile(path);
	CHECK(player.Metadata()->origin == io::MetadataOrigin::Guess);
	CHECK((player.Values() == modules::FileValues{dsp::SampleFormat::Ci8, 1e6, 0}));
	StreamCollector record(player.RecordStream());
	player.Start();
	UpdateUntil(player, [&record] { return record.TotalSamples() > 0; });

	// One after the other, before the run has ended
	PlayerSettings settings = player.Settings();
	settings.editedValues = player.Values();
	settings.editedValues->sampleRate = 2e6;
	player.SetSettings(settings);
	CHECK(player.Metadata()->origin == io::MetadataOrigin::Guess);
	settings.editedValues = player.Values();
	settings.editedValues->centerFrequency = 1701.3e6;
	player.SetSettings(settings);
	UpdateUntil(player, [&record] { return record.Runs().size() == 2 && !record.Runs()[1].blocks.empty(); });
	CHECK(player.Metadata()->origin == io::MetadataOrigin::Edited);
	CHECK_EQUAL(player.SampleRate(), 2e6);
	CHECK_EQUAL(player.CenterFrequency(), 1701.3e6);
	CloseAndWait(player);
	record.Close();
	CHECK_EQUAL(record.Runs()[0].blocks[0].centerFrequency, 0.0);
	CHECK_EQUAL(record.Runs()[1].stream.sampleRate, 2e6);
	CHECK_EQUAL(record.Runs()[1].blocks[0].centerFrequency, 1701.3e6);
}

TEST(PlayerTellsWhatIsWrongWithTheMetadata)
{
	const test::TemporaryFolder folder;
	folder.Write("band.sigmf-data", std::string(400'000, '\x10'));
	PlayerSource player;
	player.OpenFile(folder.Write("band.sigmf-meta", "{"));
	CHECK(IsStopped(player));
	CHECK_EQUAL(player.GetStatus().error.View(), "The metadata file is damaged");
	player.Start();
	CHECK(player.GetStatus().state == SourceState::Running);
	CHECK(player.GetStatus().error.IsEmpty());
	CloseAndWait(player);
}

TEST(EditsRestartTheRunWhereItWas)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	PlayerSettings settings = {.file = WriteNumberedFile(folder), .loop = false};
	player.SetSettings(settings);
	StreamCollector record(player.RecordStream());
	player.Start();
	UpdateUntil(player, [&record] { return record.TotalSamples() > 5000; });
	settings.editedValues = player.Values();
	settings.editedValues->centerFrequency = 145e6;
	player.SetSettings(settings);
	CHECK_EQUAL(player.CenterFrequency(), 98e6);
	UpdateUntil(player, [&player] { return IsStopped(player); });
	CHECK_EQUAL(player.CenterFrequency(), 145e6);
	CloseAndWait(player);
	record.Close();

	CHECK_EQUAL(record.Runs().size(), 2u);
	const StreamCollector::Run before = record.Runs()[0];
	const StreamCollector::Run after = record.Runs()[1];
	CHECK(before.ends == std::vector{RunEnd::Restarting});
	CHECK_EQUAL(before.blocks[0].centerFrequency, 98e6);
	CHECK_EQUAL(after.blocks[0].centerFrequency, 145e6);
	// Nothing is missing between the two runs
	CHECK_EQUAL(before.SampleCount() + after.SampleCount(), uint64_t(kFileSamples));
	CHECK_EQUAL(Numbers(after)[0], Numbers(before).back() + 1);
}

TEST(PlayerMeasuresEveryFileItOpens)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = WriteNumberedFile(folder);
	PlayerSource player;
	const auto isRising = [&player](bool rising)
	{
		const std::span<const float> envelope = player.Envelope();
		return !envelope.empty() && (envelope.front() < envelope.back()) == rising;
	};
	CHECK(player.Envelope().empty());
	player.OpenFile(path);
	// The numbers rise along the file
	UpdateUntil(player, [&isRising] { return isRising(true); });

	// The same file again, changed on the disk to fall along it
	std::string data;
	for (int32_t i = kFileSamples - 1; i >= 0; --i)
		data.append(reinterpret_cast<const char*>(&i), sizeof(i));
	folder.Write("numbers.sigmf-data", data);
	player.OpenFile(path);
	CHECK(player.Envelope().empty());
	UpdateUntil(player, [&isRising] { return isRising(false); });
	CloseAndWait(player);
}

TEST(PlayerDoesNotStartWithoutSamples)
{
	const test::TemporaryFolder folder;
	folder.Write("tiny.sigmf-data", "1234");
	const std::filesystem::path path =
		folder.Write("tiny.sigmf-meta", R"({"global": {"core:datatype": "ci16_le", "core:sample_rate": 1e6}})");
	PlayerSource player;
	player.SetSettings({.file = path, .editedValues = {{dsp::SampleFormat::Cf32, 1e6, 0}}});
	CHECK_EQUAL(player.Duration(), 0.0);
	player.Start();
	CHECK(IsStopped(player));
	CHECK_EQUAL(std::string(player.GetStatus().error.View()), "The recording is empty");
	CloseAndWait(player);
}

TEST(StopDuringARestartEndsTheRunForGood)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	PlayerSettings settings = {.file = WriteNumberedFile(folder)};
	player.SetSettings(settings);
	StreamCollector dsp(player.DspStream());
	player.Start();
	UpdateUntil(player, [&dsp] { return dsp.TotalSamples() > 0; });
	settings.decimation = 2;
	player.SetSettings(settings);
	player.Stop();
	CloseAndWait(player);
	dsp.Close();
	CHECK_EQUAL(dsp.Runs().size(), 1u);
	CHECK(dsp.Runs()[0].ends.back() == RunEnd::Stopped);
}

TEST(StopAfterTheOldRunHasEndedIsFinal)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	PlayerSettings settings = {.file = WriteNumberedFile(folder)};
	player.SetSettings(settings);
	StreamCollector dsp(player.DspStream());
	player.Start();
	UpdateUntil(player, [&dsp] { return dsp.TotalSamples() > 0; });
	settings.decimation = 2;
	player.SetSettings(settings);
	while (dsp.Runs()[0].ends.empty())
		std::this_thread::sleep_for(1ms);
	player.Stop();
	// Leaving the stream would end it for the consumer as well, so it stays until it has seen the end
	UpdateUntil(player, [&dsp] { return dsp.Runs()[0].ends.back() == RunEnd::Stopped; });
	CloseAndWait(player);
	dsp.Close();
	CHECK_EQUAL(dsp.Runs().size(), 1u);
	CHECK(dsp.Runs()[0].ends == std::vector<RunEnd>({RunEnd::Restarting, RunEnd::Stopped}));
}

TEST(JumpRightAfterTheStartIsNotLost)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	player.SetSettings({.file = WriteNumberedFile(folder), .loop = false});
	for (int round = 0; round < 10; ++round)
	{
		StreamCollector record(player.RecordStream());
		player.Start();
		player.Seek(0.125);
		UpdateUntil(player, [&player] { return IsStopped(player); });
		record.Close();
		CHECK(std::ranges::contains(Numbers(record.Runs()[0]), 25'000));
		CHECK(record.Runs()[0].SampleCount() < 10'000);
		player.Seek(0);
	}
	CloseAndWait(player);
}

// Somebody keeps more blocks than it has reserved, until there are none left for the player
TEST(PlayerGoesOnWithoutBlocks)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	player.SetSettings({.file = WriteNumberedFile(folder), .loop = true});
	auto reader = base::MakeRef<dsp::StreamReader>(100ms);
	player.RecordStream().Add(reader);
	player.Start();

	std::vector<dsp::BlockRef> blocks;
	std::vector<std::pair<dsp::BlockInfo, int32_t>> received; // with the number of the first sample
	const auto readBlocks = [&]
	{
		while (const dsp::BlockRef block = reader->TryRead().block)
		{
			int32_t number = 0;
			std::memcpy(&number, block->Bytes().data(), sizeof(number));
			received.emplace_back(block->Info(), number);
			blocks.push_back(block);
		}
	};
	const auto takeAllBlocks = [&]
	{
		UpdateUntil(player, [&]
		{
			const size_t countBefore = blocks.size();
			std::this_thread::sleep_for(40ms);
			readBlocks();
			return !blocks.empty() && blocks.size() == countBefore;
		});
	};
	const auto readOn = [&]
	{
		const size_t countBefore = received.size();
		UpdateUntil(player, [&]
		{
			blocks.clear();
			readBlocks();
			return received.size() > countBefore + 10;
		});
	};
	takeAllBlocks();
	readOn();
	takeAllBlocks();
	player.Seek(0.05);
	std::this_thread::sleep_for(30ms);
	readOn();
	blocks.clear();
	player.RecordStream().Remove(*reader);
	// Lets go of what is still queued
	while (reader->TryRead().kind != dsp::StreamItem::Kind::Nothing)
	{
	}
	CloseAndWait(player);

	int jumpCount = 0;
	int gapCount = 0;
	int64_t offset = 0; // between the file and the stream
	uint64_t nextSample = 0;
	for (const auto& [info, number] : received)
	{
		gapCount += info.firstSample != nextSample ? 1 : 0;
		nextSample = info.firstSample + 1600;
		if (info.jumped)
		{
			++jumpCount;
			offset = number - static_cast<int64_t>(info.firstSample);
		}
		// What was lost is missing in both
		CHECK_EQUAL((static_cast<int64_t>(info.firstSample) + offset - number) % kFileSamples, 0);
	}
	CHECK_EQUAL(gapCount, 2);
	CHECK_EQUAL(jumpCount, 1);
}

TEST(AnotherFileStopsTheFirst)
{
	const test::TemporaryFolder first;
	const test::TemporaryFolder second;
	PlayerSource player;
	player.SetSettings({.file = WriteNumberedFile(first)});
	StreamCollector record(player.RecordStream());
	player.Start();
	UpdateUntil(player, [&record] { return record.TotalSamples() > 0; });
	player.SetSettings({.file = WriteNumberedFile(second, 1000)});
	UpdateUntil(player, [&player] { return IsStopped(player); });
	player.Update();
	CHECK_NEAR(player.Duration(), 0.005, 1e-9);
	CHECK_EQUAL(player.Position(), 0.0);

	player.SetSettings({.file = first.Path() / "missing.sigmf-meta"});
	CHECK(player.GetStatus().state == SourceState::Unavailable);
	CHECK_EQUAL(player.GetStatus().error.View(),
		"The file with its samples, missing.sigmf-data, can't be opened.");
	player.SetSettings({.file = first.Path() / (std::string(100, 'n') + ".sigmf-meta")});
	CHECK_EQUAL(player.GetStatus().error.View(),
		"The file with its samples, " + std::string(80, 'n') + "…, can't be opened.");
	CHECK(player.Transport() == nullptr);
	player.Start();
	CHECK(player.GetStatus().state == SourceState::Unavailable);
	CloseAndWait(player);
}

TEST(PlayerOpensTheSameFileAgain)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Path() / "numbers.sigmf-meta";
	PlayerSource player;
	player.OpenFile(path);
	CHECK(player.GetStatus().state == SourceState::Unavailable);
	CHECK_EQUAL(player.GetStatus().device.View(), "No file");

	WriteNumberedFile(folder);
	player.OpenFile(path);
	CHECK(player.File() == path);
	CHECK(player.GetStatus().state == SourceState::Stopped);
	CHECK(player.GetStatus().error.IsEmpty());
	// The time zone decides about the rest: it is midnight in UTC
	CHECK(player.GetStatus().device.View().starts_with("File · recorded 202"));
	CHECK(player.GetStatus().device.View().ends_with(":00") || player.GetStatus().device.View().ends_with("0 UTC"));
	CloseAndWait(player);
}

TEST(LockedPlayerKeepsItsStream)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = WriteNumberedFile(folder);
	PlayerSource player;
	player.SetSettings({.file = path, .decimation = 2});
	player.SetLock("Baseband");
	player.SetSettings({.file = "other.sigmf-meta", .corrections = {.dcBlock = true}, .decimation = 8, .loop = false});
	CHECK(player.Settings().file == path);
	CHECK_EQUAL(player.Settings().decimation, 2);
	CHECK(!player.Settings().loop);
	// This doesn't interrupt the samples
	CHECK(player.Settings().corrections.dcBlock);
	player.OpenFile("other.sigmf-meta");
	CHECK(player.File() == path);
	player.SetLock("");
	player.SetSettings({.file = path, .decimation = 7});
	CHECK_EQUAL(player.Settings().decimation, 4);
	CloseAndWait(player);
}

TEST(PlayerKnowsWhatIsRecorded)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	CHECK_EQUAL(player.RecordStreamInfo().sampleRate, 0.0);
	player.OpenFile(WriteNumberedFile(folder));
	dsp::StreamInfo stream = player.RecordStreamInfo();
	CHECK(stream.format == player.Metadata()->format);
	CHECK_EQUAL(stream.sampleRate, player.Metadata()->sampleRate);
	PlayerSettings settings = player.Settings();
	settings.decimation = 2;
	player.SetSettings(settings);
	stream = player.RecordStreamInfo();
	CHECK(stream.format == dsp::SampleFormat::Cf32);
	CHECK_EQUAL(stream.sampleRate, player.SampleRate());

	CHECK_EQUAL(player.DescribeHardware(IqStreamKind::Record), "Copied from numbers.sigmf-meta: Test");
	settings.corrections = {.dcBlock = true, .iqBalancer = true};
	player.SetSettings(settings);
	CHECK_EQUAL(player.DescribeHardware(IqStreamKind::Record),
		"Copied from numbers.sigmf-meta, DC block, IQ balancer: Test");
	// Without decimation, it is a copy of the file's own samples
	settings.decimation = 1;
	player.SetSettings(settings);
	CHECK_EQUAL(player.DescribeHardware(IqStreamKind::Record), "Copied from numbers.sigmf-meta: Test");
	CHECK_EQUAL(player.DescribeHardware(IqStreamKind::Dsp),
		"Copied from numbers.sigmf-meta, DC block, IQ balancer: Test");
	player.Close();
}

TEST(PlayerCorrectsItsSamples)
{
	const test::TemporaryFolder folder;
	folder.Write("offset.sigmf-data", std::string(400'000, 64)); // 0.5 + 0.5i
	const std::filesystem::path file = folder.Write("offset.sigmf-meta",
		R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1e6}, "captures": [{"core:sample_start": 0}]})");
	PlayerSource player;
	StreamCollector dsp(player.DspStream());
	player.OpenFile(file);
	PlayerSettings settings = player.Settings();
	settings.corrections.dcBlock = true;
	player.SetSettings(settings);
	player.Start();
	UpdateUntil(player, [&dsp] { return dsp.TotalSamples() > 50'000; });
	CloseAndWait(player);
	dsp.Close();
	const std::vector<std::byte> bytes = dsp.Runs()[0].bytes;
	CHECK(bytes.size() > 50'000 * sizeof(std::complex<float>));
	std::vector<std::complex<float>> samples(bytes.size() / sizeof(std::complex<float>));
	std::memcpy(samples.data(), bytes.data(), bytes.size());
	for (const std::complex<float> sample : samples)
		CHECK(std::abs(sample) < 1e-6f);
}

TEST(PlayerBalancesOnlyWhatHasImages)
{
	const test::TemporaryFolder folder;
	folder.Write("band.sigmf-data", std::string(4000, '\0'));
	const auto describe = [&folder](std::string_view description)
	{
		return folder.Write("band.sigmf-meta", std::format(R"({{
			"global": {{"core:datatype": "ci8", "core:sample_rate": 1e6, "core:description": "{}"}},
			"captures": [{{"core:sample_start": 0}}]}})", description));
	};
	const auto canBalance = [&](std::string_view description)
	{
		PlayerSource player;
		player.OpenFile(describe(description));
		CHECK(!player.Settings().corrections.iqBalancer);
		PlayerSettings settings = player.Settings();
		settings.corrections = {.dcBlock = true, .iqBalancer = true};
		player.SetSettings(settings);
		CHECK(player.Settings().corrections.dcBlock);
		CHECK_EQUAL(player.Settings().corrections.iqBalancer, player.CanBalance());

		// Also after a restart of the app, but not for another file
		PlayerSource copy;
		CHECK(copy.LoadState(player.SaveState(), modules::StateUse::Session).has_value());
		CHECK(copy.Settings() == player.Settings());
		copy.OpenFile(describe(description));
		CHECK(copy.Settings().corrections == modules::IqCorrections());
		CloseAndWait(player);
		CloseAndWait(copy);
		return settings.corrections.iqBalancer && player.CanBalance();
	};
	CHECK(canBalance(""));
	CHECK(canBalance("HackRF One, LNA 8 dB, VGA 26 dB"));
	CHECK(canBalance("HackRF One, LNA 8 dB, VGA 26 dB, DC block; decimated by 4"));
	CHECK(!canBalance("HackRF One, LNA 8 dB, VGA 26 dB, DC block, IQ balancer; decimated by 4"));
	CHECK(!canBalance("Copied from x.sigmf-meta, IQ balancer: HackRF One, LNA 8 dB, VGA 26 dB"));
	CHECK(!canBalance("HackRF One, LNA 8 dB, VGA 26 dB; cut out of a span of 8 MHz"));

	// A file that changed in the meantime
	PlayerSource player;
	CHECK(player.LoadState(std::format(R"({{"file": "{}", "corrections": {{"iqBalancer": true}}}})",
		describe("IQ, IQ balancer").string()), modules::StateUse::Session).has_value());
	CHECK(!player.Settings().corrections.iqBalancer);
	CloseAndWait(player);
}

TEST(PlayerStateSurvivesSaving)
{
	const test::TemporaryFolder folder;
	std::filesystem::create_directory(folder.Path() / "Žluť \"1\"");
	const test::TemporaryFolder other;
	PlayerSource player;
	player.SetSettings({
		.file = folder.Path() / "Žluť \"1\"" / "x.sigmf-meta",
		.editedValues = {{dsp::SampleFormat::Cu8, 2.4e6, 433.92e6}},
		.corrections = {.dcBlock = true, .iqBalancer = true},
		.decimation = 8,
		.loop = false,
	});
	PlayerSource copy;
	CHECK(copy.LoadState(player.SaveState(), modules::StateUse::Session).has_value());
	CHECK(copy.Settings() == player.Settings());
	// By name, so that the order of the formats may change
	CHECK(player.SaveState().contains("\"Cu8\""));

	// Missing fields get their defaults, unknown ones are ignored, and damaged state changes nothing
	CHECK(copy.LoadState(R"({"decimation": 2, "unknown": [1]})", modules::StateUse::Session).has_value());
	CHECK((copy.Settings() == PlayerSettings{.decimation = 2}));
	for (const std::string_view damaged : {"", "{", "[]", R"({"decimation": "two"})", R"({"decimation": 2)"})
		CHECK(!copy.LoadState(damaged, modules::StateUse::Session).has_value());
	CHECK((copy.Settings() == PlayerSettings{.decimation = 2}));

	// Linux allows every byte in a file's name
	player.SetSettings({.file = "/line\nbreak\x01.sigmf-meta", .decimation = 4});
	CHECK(copy.LoadState(player.SaveState(), modules::StateUse::Session).has_value());
	CHECK(copy.Settings() == player.Settings());
	player.SetSettings({.file = "/latin1-\xe9.sigmf-meta", .decimation = 8});
	CHECK(copy.LoadState(player.SaveState(), modules::StateUse::Session).has_value());
	CHECK((copy.Settings() == PlayerSettings{.decimation = 8}));
	CloseAndWait(player);
	CloseAndWait(copy);
}

TEST(PlayerClosesOnlyWhenAllBlocksAreBack)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	player.SetSettings({.file = WriteNumberedFile(folder)});
	auto reader = base::MakeRef<dsp::StreamReader>(100ms);
	player.DspStream().Add(reader);
	player.Start();
	UpdateUntil(player, [&reader] { return reader->Health().fill > 0.3f; });
	player.Close();
	for (int i = 0; i < 100; ++i)
	{
		player.Update();
		std::this_thread::sleep_for(1ms);
	}
	CHECK(!player.IsClosed());
	// The end comes first, and the read after it lets go of the run
	while (reader->TryRead().kind != dsp::StreamItem::Kind::Nothing)
	{
	}
	UpdateUntil(player, [&player] { return player.IsClosed(); });
}

TEST(PlayerDoesNotGiveTheRestOfARunToThoseThatComeLate)
{
	const test::TemporaryFolder folder;
	PlayerSource player;
	player.SetSettings({.file = WriteNumberedFile(folder), .loop = true});
	player.Start();
	PlayerSettings settings = player.Settings();
	settings.decimation = 2;
	player.SetSettings(settings);
	StreamCollector afterChange(player.DspStream());
	UpdateUntil(player, [&] { return !afterChange.Runs().empty(); });
	player.Stop();
	StreamCollector afterStop(player.DspStream());
	UpdateUntil(player, [&] { return IsStopped(player); });
	CloseAndWait(player);
	afterChange.Close();
	afterStop.Close();
	CHECK_EQUAL(afterChange.Runs().size(), 1u);
	CHECK_EQUAL(afterChange.Runs()[0].stream.sampleRate, kSampleRate / 2.0);
	CHECK(afterStop.Runs().empty());
}
