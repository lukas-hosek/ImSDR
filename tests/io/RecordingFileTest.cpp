// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/RecordingFile.hpp"
#include "io/RecordingName.hpp"
#include "io/BasebandReader.hpp"
#include "io/WavWriter.hpp"
#include "support/Ci16Samples.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <vector>

#include <signal.h>
#include <sys/resource.h>

using namespace std::chrono_literals;

// 13 December 2026, 08:30:15.25 UTC
static const std::chrono::system_clock::time_point kRecordingTime =
	std::chrono::sys_days(std::chrono::year_month_day(2026y, std::chrono::December, 13d)) + 8h + 30min + 15s + 250ms;

static std::string ExpandName(std::string_view pattern, io::RecordingNameFields fields = {})
{
	fields.time = kRecordingTime;
	return io::ExpandRecordingName(pattern, fields);
}

static std::vector<std::byte> ReadFileBytes(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	std::vector<char> text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	return std::vector<std::byte>(reinterpret_cast<const std::byte*>(text.data()),
		reinterpret_cast<const std::byte*>(text.data()) + text.size());
}

static uint64_t ReadLittleEndian(std::span<const std::byte> bytes, size_t offset, size_t byteCount)
{
	uint64_t value = 0;
	for (size_t i = 0; i < byteCount; ++i)
		value |= uint64_t(bytes[offset + i]) << (8 * i);
	return value;
}

static std::string ReadTag(std::span<const std::byte> bytes, size_t offset)
{
	return std::string(reinterpret_cast<const char*>(bytes.data() + offset), 4);
}

// While it lives, files can't grow beyond so many bytes, as on a full disk
class FileSizeLimit final
{
public:
	explicit FileSizeLimit(rlim_t bytes) : _oldHandler(signal(SIGXFSZ, SIG_IGN)) // which would end the program
	{
		getrlimit(RLIMIT_FSIZE, &_oldLimit);
		const rlimit limit = {.rlim_cur = bytes, .rlim_max = _oldLimit.rlim_max};
		setrlimit(RLIMIT_FSIZE, &limit);
	}
	~FileSizeLimit()
	{
		setrlimit(RLIMIT_FSIZE, &_oldLimit);
		signal(SIGXFSZ, _oldHandler);
	}
	FileSizeLimit(const FileSizeLimit&) = delete;
	FileSizeLimit& operator=(const FileSizeLimit&) = delete;

private:
	rlimit _oldLimit = {};
	void (*_oldHandler)(int);
};

static io::RecordingFileSpec MakeSpec(const test::TemporaryFolder& folder, io::FileFormat format,
	std::string name = "Test")
{
	return {
		.format = format,
		.folder = folder.Path(),
		.name = std::move(name),
		.sampleFormat = dsp::SampleFormat::Ci16,
		.sampleRate = 48'000,
		.frameBytes = 1024,
		.description = "HackRF One, LNA 24 dB",
	};
}

static const io::SigMfCapture kFirstCapture = {.frequency = 100e6, .time = kRecordingTime, .globalIndex = 0};

TEST(NamePatternFillsInEveryField)
{
	CHECK_EQUAL(ExpandName("{date} {time} {mode} {freq}", {.mode = "WFM", .centerFrequency = 96.6e6}),
		"2026-12-13 08-30-15 UTC WFM 96.6 MHz");
	CHECK_EQUAL(ExpandName("{label}_{format}", {.label = "Radio 2", .format = "ci8"}), "Radio 2_ci8");
	// Only the decimals that it needs, to the Hz
	CHECK_EQUAL(ExpandName("{freq}", {.centerFrequency = 1'703e6}), "1703 MHz");
	CHECK_EQUAL(ExpandName("{freq}", {.centerFrequency = 446'006'250}), "446.00625 MHz");
	CHECK_EQUAL(ExpandName("{freq}", {.centerFrequency = 10'489'550'001}), "10489.550001 MHz");
	CHECK_EQUAL(ExpandName("{rate}", {.sampleRate = 20e6}), "20M");
	CHECK_EQUAL(ExpandName("{rate}", {.sampleRate = 2.5e6}), "2.5M");
	CHECK_EQUAL(ExpandName("{rate}", {.sampleRate = 500e3}), "500k");
	CHECK_EQUAL(ExpandName("{rate}", {.sampleRate = 500}), "500");
}

TEST(NamePatternKeepsWhatItDoesntKnow)
{
	CHECK_EQUAL(ExpandName("{foo}_{date"), "{foo}_{date");
	CHECK_EQUAL(ExpandName("a{}b{{label}}", {.label = "Radio 2"}), "a{}b{Radio 2}");
	// Nor what this recording doesn't have
	CHECK_EQUAL(ExpandName("{label} {mode} {format}"), "{label} {mode} {format}");
}

TEST(NameLosesWhatAFileNameCantHave)
{
	CHECK_EQUAL(ExpandName("{label}", {.label = "A/B:C?\"<x>|*\\"}), "A_B_C___x____");
	CHECK_EQUAL(ExpandName("{label}. .", {.label = "Radio"}), "Radio");
	CHECK_EQUAL(ExpandName("{label}", {.label = " ."}), "Recording");
	CHECK_EQUAL(ExpandName(""), "Recording");
	CHECK_EQUAL(ExpandName("Über {label}", {.label = "Funk 2.5"}), "Über Funk 2.5");
}

TEST(RecordingGetsAFreeName)
{
	const test::TemporaryFolder folder;
	folder.Write("Test.wav", "taken");
	auto wav = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Wav), kFirstCapture);
	CHECK(wav.has_value());
	CHECK_EQUAL((*wav)->Path().filename().string(), "Test_2.wav");
	CHECK(ReadFileBytes(folder.Path() / "Test.wav").size() == 5);

	// Either file of a SigMF recording takes the name
	folder.Write("Test.sigmf-meta", "taken");
	auto sigMf = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::SigMf), kFirstCapture);
	CHECK_EQUAL((*sigMf)->Path().filename().string(), "Test_2.sigmf-data");
	CHECK(std::filesystem::exists(folder.Path() / "Test_2.sigmf-meta"));
	auto next = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::SigMf), kFirstCapture);
	CHECK_EQUAL((*next)->Path().filename().string(), "Test_3.sigmf-data");

	// A dot in the name is no extension
	auto dotted = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Wav, "Radio 2.5"), kFirstCapture);
	CHECK_EQUAL((*dotted)->Path().filename().string(), "Radio 2.5.wav");
}

TEST(MissingFolderIsMade)
{
	const test::TemporaryFolder folder;
	io::RecordingFileSpec spec = MakeSpec(folder, io::FileFormat::Wav);
	spec.folder = folder.Path() / "ImSDR" / "Recordings";
	auto file = io::CreateRecordingFile(spec, kFirstCapture);
	CHECK(file.has_value());
	CHECK(std::filesystem::is_regular_file(spec.folder / "Test.wav"));
}

TEST(FolderThatCantBeMadeIsAnError)
{
	const test::TemporaryFolder folder;
	folder.Write("file", "");
	io::RecordingFileSpec spec = MakeSpec(folder, io::FileFormat::SigMf);
	spec.folder = folder.Path() / "file";
	CHECK_EQUAL(io::CreateRecordingFile(spec, kFirstCapture).error(), "Can't create the folder");
	spec.folder = folder.Path() / "file" / "below";
	CHECK_EQUAL(io::CreateRecordingFile(spec, kFirstCapture).error(), "Can't create the folder");
}

TEST(SigMfRecordingReadsBackTheSame)
{
	const test::TemporaryFolder folder;
	io::RecordingFileSpec spec = MakeSpec(folder, io::FileFormat::SigMf);
	spec.sampleRate = 2e6;
	auto file = io::CreateRecordingFile(spec, kFirstCapture);
	CHECK(file.has_value());

	// The metadata is complete before the first sample
	const std::vector<std::byte> metadataBytes = ReadFileBytes(folder.Path() / "Test.sigmf-meta");
	CHECK(io::ParseSigMfMetadata(
		std::string_view(reinterpret_cast<const char*>(metadataBytes.data()), metadataBytes.size())).has_value());

	CHECK((*file)->Write(test::MakeCi16Samples(0, 1000)).has_value());
	CHECK((*file)->BeginSegment({.firstSample = 1000, .frequency = 100e6, .time = kRecordingTime + 1s,
		.globalIndex = 1500}).has_value());
	// One without samples gives way to the next one
	CHECK((*file)->Write(test::MakeCi16Samples(1500, 200)).has_value());
	CHECK((*file)->BeginSegment({.firstSample = 1200, .frequency = 100e6, .globalIndex = 1800}).has_value());
	CHECK((*file)->BeginSegment({.firstSample = 1200, .frequency = 100e6, .time = kRecordingTime + 2s,
		.globalIndex = 1900}).has_value());
	CHECK((*file)->Write(test::MakeCi16Samples(1900, 100)).has_value());
	CHECK((*file)->Finish().has_value());
	CHECK(!std::filesystem::exists(folder.Path() / "Test.sigmf-meta.part"));

	auto reader = io::BasebandReader::Open(folder.Path() / "Test.sigmf-meta");
	CHECK(reader.has_value());
	const io::SigMfMetadata& metadata = reader->Metadata();
	CHECK(metadata.format == dsp::SampleFormat::Ci16);
	CHECK_EQUAL(metadata.sampleRate, 2e6);
	CHECK_EQUAL(metadata.description, "HackRF One, LNA 24 dB");
	CHECK_EQUAL(reader->SampleCount(), 1300u);
	CHECK_EQUAL(metadata.captures.size(), 3u);
	CHECK(metadata.captures[0].time == kRecordingTime);
	CHECK(metadata.captures[0].globalIndex == 0u);
	CHECK_EQUAL(metadata.captures[1].firstSample, 1000u);
	CHECK(metadata.captures[1].globalIndex == 1500u);
	CHECK_EQUAL(metadata.captures[2].firstSample, 1200u);
	CHECK(metadata.captures[2].globalIndex == 1900u);
	CHECK(metadata.captures[2].time == kRecordingTime + 2s);

	std::vector<std::byte> samples(1300 * 4);
	CHECK(reader->Read(0, samples));
	std::vector<std::byte> expected = test::MakeCi16Samples(0, 1000);
	std::ranges::copy(test::MakeCi16Samples(1500, 200), std::back_inserter(expected));
	std::ranges::copy(test::MakeCi16Samples(1900, 100), std::back_inserter(expected));
	CHECK(samples == expected);
}

TEST(SigMfMetadataHasOnlyStandardFields)
{
	const std::string json = io::FormatSigMfMetadata({
		.format = dsp::SampleFormat::Ci8,
		.sampleRate = 8e6,
		.captures = {kFirstCapture},
	});
	CHECK(json.contains(R"("core:datatype": "ci8")"));
	CHECK(json.contains(R"("core:version": "1.2.0")"));
	CHECK(json.contains(R"("core:recorder": "ImSDR")"));
	CHECK(json.contains(R"("core:datetime": "2026-12-13T08:30:15.250000Z")"));
	CHECK(json.contains(R"("annotations": [])"));
	CHECK(!json.contains("core:description"));
	CHECK(!json.contains("core:hw"));
}

TEST(WavHeaderFollowsTheSamples)
{
	const test::TemporaryFolder folder;
	auto file = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Wav), kFirstCapture);
	const std::filesystem::path path = folder.Path() / "Test.wav";
	CHECK((*file)->Write(test::MakeCi16Samples(0, 100)).has_value());
	CHECK((*file)->Flush().has_value());

	std::vector<std::byte> bytes = ReadFileBytes(path);
	CHECK_EQUAL(bytes.size(), 80u + 400u);
	CHECK_EQUAL(ReadTag(bytes, 0), "RIFF");
	CHECK_EQUAL(ReadLittleEndian(bytes, 4, 4), 72u + 400u);
	CHECK_EQUAL(ReadTag(bytes, 8), "WAVE");
	CHECK_EQUAL(ReadTag(bytes, 12), "JUNK");
	CHECK_EQUAL(ReadLittleEndian(bytes, 16, 4), 28u);
	CHECK_EQUAL(ReadTag(bytes, 48), "fmt ");
	CHECK_EQUAL(ReadLittleEndian(bytes, 56, 2), 1u);
	CHECK_EQUAL(ReadLittleEndian(bytes, 58, 2), 2u);
	CHECK_EQUAL(ReadLittleEndian(bytes, 60, 4), 48'000u);
	CHECK_EQUAL(ReadLittleEndian(bytes, 64, 4), 192'000u);
	CHECK_EQUAL(ReadLittleEndian(bytes, 68, 2), 4u);
	CHECK_EQUAL(ReadLittleEndian(bytes, 70, 2), 16u);
	CHECK_EQUAL(ReadTag(bytes, 72), "data");
	CHECK_EQUAL(ReadLittleEndian(bytes, 76, 4), 400u);
	CHECK(std::ranges::equal(std::span(bytes).subspan(80), test::MakeCi16Samples(0, 100)));

	// Until the next Flush() the header still gives what it had
	CHECK((*file)->Write(test::MakeCi16Samples(100, 50)).has_value());
	CHECK((*file)->Flush().has_value());
	CHECK_EQUAL(ReadLittleEndian(ReadFileBytes(path), 76, 4), 600u);
	CHECK((*file)->Finish().has_value());
	CHECK_EQUAL(ReadLittleEndian(ReadFileBytes(path), 4, 4), 72u + 600u);
}

TEST(WavFinishKeepsOnlyWholeFrames)
{
	const test::TemporaryFolder folder;
	auto file = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Wav), kFirstCapture);
	const std::vector<std::byte> samples = test::MakeCi16Samples(0, 10);
	CHECK((*file)->Write(std::span(samples).first(38)).has_value());
	CHECK((*file)->Finish().has_value());
	const std::vector<std::byte> bytes = ReadFileBytes(folder.Path() / "Test.wav");
	CHECK_EQUAL(bytes.size(), 80u + 36u);
	CHECK_EQUAL(ReadLittleEndian(bytes, 76, 4), 36u);
}

// A write that fails leaves samples in the stream's buffer, which closing it writes once more if there is room again
TEST(WavKeepsNothingFromAfterAnError)
{
	const test::TemporaryFolder folder;
	auto file = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Wav), kFirstCapture);
	const std::vector<std::byte> samples = test::MakeCi16Samples(0, 1000);
	{
		// Room for the header and 500 frames
		const FileSizeLimit limit(80 + 2000);
		const bool wasWritten = (*file)->Write(samples).has_value() && (*file)->Flush().has_value();
		CHECK(!wasWritten);
	}
	static_cast<void>((*file)->Finish());
	const std::vector<std::byte> bytes = ReadFileBytes(folder.Path() / "Test.wav");
	CHECK_EQUAL(bytes.size(), 80u + 2000u);
	CHECK_EQUAL(ReadLittleEndian(bytes, 76, 4), 2000u);
	CHECK(std::ranges::equal(std::span(bytes).subspan(80), std::span(samples).first(2000)));
}

TEST(WavHeaderBecomesRf64Beyond4Gb)
{
	// The largest file that RIFF can describe
	const uint64_t largestRiffData = 0xFFFFFFFFu - 72u;
	const auto riff = io::WavWriter::MakeHeader(48'000, largestRiffData);
	CHECK_EQUAL(ReadTag(riff, 0), "RIFF");
	CHECK_EQUAL(ReadLittleEndian(riff, 4, 4), 0xFFFFFFFFu);
	CHECK_EQUAL(ReadTag(riff, 12), "JUNK");
	CHECK_EQUAL(ReadLittleEndian(riff, 76, 4), largestRiffData);

	const uint64_t dataBytes = largestRiffData + 1;
	const auto rf64 = io::WavWriter::MakeHeader(48'000, dataBytes);
	CHECK_EQUAL(ReadTag(rf64, 0), "RF64");
	CHECK_EQUAL(ReadLittleEndian(rf64, 4, 4), 0xFFFFFFFFu);
	CHECK_EQUAL(ReadTag(rf64, 8), "WAVE");
	CHECK_EQUAL(ReadTag(rf64, 12), "ds64");
	CHECK_EQUAL(ReadLittleEndian(rf64, 16, 4), 28u);
	CHECK_EQUAL(ReadLittleEndian(rf64, 20, 8), dataBytes + 72);
	CHECK_EQUAL(ReadLittleEndian(rf64, 28, 8), dataBytes);
	CHECK_EQUAL(ReadLittleEndian(rf64, 36, 8), dataBytes / 4);
	CHECK_EQUAL(ReadLittleEndian(rf64, 44, 4), 0u);
	CHECK_EQUAL(ReadTag(rf64, 48), "fmt ");
	CHECK_EQUAL(ReadTag(rf64, 72), "data");
	CHECK_EQUAL(ReadLittleEndian(rf64, 76, 4), 0xFFFFFFFFu);
}

TEST(WavFileBecomesRf64Beyond4Gb)
{
	const test::TemporaryFolder folder;
	auto file = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Wav), kFirstCapture);
	CHECK((*file)->Write(test::MakeCi16Samples(0, 100)).has_value());
	CHECK((*file)->Flush().has_value());
	// Sparse: takes up no space on the disk. Finish() goes by the file's size.
	constexpr uint64_t kDataBytes = 5'000'000'000;
	const std::filesystem::path path = folder.Path() / "Test.wav";
	std::filesystem::resize_file(path, 80 + kDataBytes + 3);
	CHECK((*file)->Finish().has_value());

	CHECK_EQUAL(std::filesystem::file_size(path), 80 + kDataBytes);
	std::array<std::byte, 80> header;
	std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(header.data()), header.size());
	CHECK(header == io::WavWriter::MakeHeader(48'000, kDataBytes));
	CHECK_EQUAL(ReadTag(header, 0), "RF64");
}

TEST(WavHoldsOnly16BitSamples)
{
	const test::TemporaryFolder folder;
	io::RecordingFileSpec spec = MakeSpec(folder, io::FileFormat::Wav);
	spec.sampleFormat = dsp::SampleFormat::Cf32;
	CHECK(!io::CreateRecordingFile(spec, kFirstCapture).has_value());
	CHECK(std::filesystem::is_empty(folder.Path()));
}

TEST(CaduFileHasNothingButItsFrames)
{
	const test::TemporaryFolder folder;
	folder.Write("Test.cadu", "taken");
	auto file = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Cadu), kFirstCapture);
	const std::filesystem::path path = folder.Path() / "Test_2.cadu";
	CHECK((*file)->Path() == path);
	CHECK(ReadFileBytes(path).empty());

	const std::vector<std::byte> frames = test::MakeCi16Samples(0, 5 * 256);
	CHECK((*file)->Write(std::span(frames).first(2 * 1024)).has_value());
	CHECK((*file)->Flush().has_value());
	CHECK_EQUAL(std::filesystem::file_size(path), 2u * 1024u);
	// A CADU file has no place for it
	CHECK((*file)->BeginSegment({.firstSample = 2, .frequency = 100e6}).has_value());
	CHECK((*file)->Write(std::span(frames).subspan(2 * 1024)).has_value());
	CHECK((*file)->Finish().has_value());
	CHECK(ReadFileBytes(path) == frames);
	CHECK_EQUAL(std::filesystem::file_size(folder.Path() / "Test.cadu"), 5u);
}

TEST(CaduFileWithoutFramesIsEmpty)
{
	const test::TemporaryFolder folder;
	auto file = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Cadu), kFirstCapture);
	CHECK((*file)->Finish().has_value());
	CHECK_EQUAL(std::filesystem::file_size(folder.Path() / "Test.cadu"), 0u);
}

TEST(CaduFileEndsWithAWholeFrameAfterAnError)
{
	const test::TemporaryFolder folder;
	auto file = io::CreateRecordingFile(MakeSpec(folder, io::FileFormat::Cadu), kFirstCapture);
	const std::vector<std::byte> frames = test::MakeCi16Samples(0, 20 * 256);
	{
		const FileSizeLimit limit(7 * 1024 + 500);
		const bool wasWritten = (*file)->Write(frames).has_value() && (*file)->Flush().has_value();
		CHECK(!wasWritten);
	}
	static_cast<void>((*file)->Finish());
	CHECK(std::ranges::equal(ReadFileBytes(folder.Path() / "Test.cadu"), std::span(frames).first(7 * 1024)));
}
