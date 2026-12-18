// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SigMfReader.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <array>

using namespace std::chrono_literals;
using namespace std::string_literals;

constexpr std::string_view kMinimal = R"({"global": {"core:datatype": "ci8", "core:sample_rate": 2000000}})";

static std::string ParseError(std::string_view json)
{
	const auto metadata = io::ParseSigMfMetadata(json);
	return metadata ? "" : metadata.error();
}

TEST(MetadataOfACompleteFile)
{
	const auto metadata = io::ParseSigMfMetadata(R"({
		"global": {
			"core:datatype": "ci16_le", "core:sample_rate": 2.4e6, "core:version": "1.2.0",
			"core:description": "Caf\u00e9", "core:hw": "HackRF One", "core:extensions": [{"name": "antenna"}],
			"antenna:gain": 3.5
		},
		"captures": [
			{"core:sample_start": 5000, "core:frequency": 101e6, "core:global_index": 9000},
			{"core:sample_start": 0, "core:frequency": 100e6, "core:datetime": "2026-03-01T12:34:56.5Z", "x:y": null}
		],
		"annotations": [{"core:sample_start": 0, "core:label": "FM"}]
	})");
	CHECK(metadata.has_value());
	CHECK(metadata->format == dsp::SampleFormat::Ci16);
	CHECK_EQUAL(metadata->sampleRate, 2.4e6);
	CHECK_EQUAL(metadata->description, "Café");
	CHECK_EQUAL(metadata->hardware, "HackRF One");
	CHECK_EQUAL(metadata->captures.size(), 2u);
	CHECK_EQUAL(metadata->captures[0].frequency, 100e6);
	const auto expectedTime = std::chrono::sys_days(std::chrono::year_month_day(2026y, std::chrono::March, 1d))
		+ 12h + 34min + 56s + 500ms;
	CHECK(metadata->captures[0].time == expectedTime);
	CHECK(!metadata->captures[0].globalIndex);
	CHECK_EQUAL(metadata->captures[1].firstSample, 5000u);
	CHECK(metadata->captures[1].globalIndex == 9000u);
	CHECK(!metadata->captures[1].time);
}

TEST(MissingMetadataGetsDefaults)
{
	const auto metadata = io::ParseSigMfMetadata(kMinimal);
	CHECK(metadata.has_value());
	CHECK_EQUAL(metadata->captures.size(), 1u);
	CHECK_EQUAL(metadata->captures[0].firstSample, 0u);
	CHECK_EQUAL(metadata->captures[0].frequency, 0.0);

	// The file starts before its first capture
	const auto late = io::ParseSigMfMetadata(R"({"global": {"core:datatype": "cu8", "core:sample_rate": 1},
		"captures": [{"core:sample_start": 10, "core:frequency": 98e6, "core:datetime": "2026-03-01T12:34:56Z"}]})");
	CHECK_EQUAL(late->captures.size(), 2u);
	CHECK_EQUAL(late->captures[0].firstSample, 0u);
	CHECK_EQUAL(late->captures[0].frequency, 98e6);
	CHECK(!late->captures[0].time);
}

TEST(BadMetadataIsRefused)
{
	CHECK_EQUAL(ParseError(""), "The metadata file is damaged");
	CHECK_EQUAL(ParseError("not JSON"), "The metadata file is damaged");
	CHECK_EQUAL(ParseError(kMinimal.substr(0, kMinimal.size() - 1)), "The metadata file is damaged");
	CHECK_EQUAL(ParseError(R"({"global": {"core:datatype": 8}})"), "The metadata file is damaged");
	CHECK_EQUAL(ParseError("{}"), "The metadata doesn't say what type the samples have");
	CHECK_EQUAL(ParseError(R"({"global": {"core:datatype": "rf64_be", "core:sample_rate": 1}})"),
		"Samples of type rf64_be aren't supported");
	CHECK_EQUAL(ParseError(R"({"global": {"core:datatype": "ci8"}})"), "The metadata has no sample rate");
	CHECK_EQUAL(ParseError(R"({"global": {"core:datatype": "ci8", "core:sample_rate": -5}})"),
		"The metadata has no sample rate");
	CHECK_EQUAL(ParseError(R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1, "core:num_channels": 2}})"),
		"Recordings with several channels aren't supported");
	for (const std::string_view rate : {"1e11", "1e300", "0.5"})
	{
		CHECK(ParseError(std::format(R"({{"global": {{"core:datatype": "ci8", "core:sample_rate": {}}}}})", rate))
			.starts_with("A sample rate of "));
	}
	for (const std::string_view frequency : {"1e25", "-1e25"})
	{
		CHECK_EQUAL(ParseError(std::format(R"({{"global": {{"core:datatype": "ci8", "core:sample_rate": 1}},
			"captures": [{{"core:frequency": {}}}]}})", frequency)), "The metadata has an impossible frequency");
	}
}

TEST(TimesAreExactToTheMicrosecond)
{
	for (int microsecond = 0; microsecond < 1'000'000; microsecond += 997)
	{
		const auto metadata = io::ParseSigMfMetadata(std::format(
			R"({{"global": {{"core:datatype": "ci8", "core:sample_rate": 1}},
				"captures": [{{"core:sample_start": 0, "core:datetime": "2026-03-01T00:00:00.{:06}Z"}}]}})",
			microsecond));
		const auto day = std::chrono::sys_days(std::chrono::March / 1 / 2026);
		CHECK(metadata->captures[0].time == day + std::chrono::microseconds(microsecond));
	}
}

// A copy of a played file tells its name and its description, whatever they contain
TEST(WrittenMetadataCanAlwaysBeRead)
{
	io::SigMfMetadata metadata{.sampleRate = 1e6, .captures = {{}}};
	metadata.description = "bell\x07 nul\0 esc\x1b[0m \"quoted\" caf\xE9 caf\u00E9 \U0001F4FB \xE2\x82"s;
	metadata.hardware = "\xFF\xC0\x80";
	const auto read = io::ParseSigMfMetadata(io::FormatSigMfMetadata(metadata));
	CHECK(read.has_value());
	CHECK_EQUAL(read->description,
		"bell\x07 nul\0 esc\x1b[0m \"quoted\" caf\uFFFD caf\u00E9 \U0001F4FB \uFFFD\uFFFD"s);
	CHECK_EQUAL(read->hardware, "\uFFFD\uFFFD\uFFFD");
}

TEST(CutOffMetadataIsRefused)
{
	constexpr std::string_view json = R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1e6, "a:b": [1, {}]},
		"captures": [{"core:sample_start": 0, "core:datetime": "2026-03-01T12:34:56Z"}], "annotations": []})";
	CHECK(io::ParseSigMfMetadata(json).has_value());
	for (size_t length = 0; length < json.size(); ++length)
		CHECK(!io::ParseSigMfMetadata(json.substr(0, length)).has_value());
}

TEST(BadTimesAreIgnored)
{
	for (const std::string_view time : {"", "Z", "2026-03-01", "2026-03-01T12:34:56", "2026-13-01T12:34:56Z",
		"2026-02-30T12:34:56Z", "2026-03-01T25:34:56Z", "2026-03-01T12:34:56.Z", "2026-03-01T12:34:56.1x2Z",
		"2026-03-01T12:34:56,5Z", "2026-03-01 12:34:56Z", "0001-01-01T00:00:00Z", "9999-01-01T00:00:00Z"})
	{
		const auto metadata = io::ParseSigMfMetadata(std::format(
			R"({{"global": {{"core:datatype": "ci8", "core:sample_rate": 1}},
				"captures": [{{"core:sample_start": 0, "core:datetime": "{}"}}]}})", time));
		CHECK(metadata.has_value());
		CHECK(!metadata->captures[0].time);
	}
}

TEST(EitherFileOpensTheRecording)
{
	const test::TemporaryFolder folder;
	const auto metaPath = folder.Write("a.b.sigmf-meta", kMinimal);
	const auto dataPath = folder.Write("a.b.sigmf-data", "0123456");
	for (const auto& path : {metaPath, dataPath})
	{
		auto reader = io::SigMfReader::Open(path);
		CHECK(reader.has_value());
		CHECK_EQUAL(reader->SampleCount(), 3u);
		std::array<std::byte, 4> bytes;
		CHECK(reader->Read(1, bytes));
		CHECK(bytes[0] == std::byte('2'));
		CHECK(!reader->Read(2, bytes));
		CHECK(reader->Read(0, bytes));
		CHECK(bytes[0] == std::byte('0'));
	}
}

TEST(FilesThatCannotBeRead)
{
	const test::TemporaryFolder folder;
	const auto error = [](const std::filesystem::path& path)
	{
		const auto reader = io::SigMfReader::Open(path);
		return reader ? "" : reader.error();
	};
	CHECK_EQUAL(error(folder.Path() / "missing.sigmf-meta"), "The metadata file can't be opened");
	CHECK_EQUAL(error(folder.Write("audio.wav", "")), "This isn't a SigMF recording");
	const auto path = folder.Write("a.sigmf-meta", kMinimal);
	CHECK_EQUAL(error(path), "The data file can't be opened");
	folder.Write("a.sigmf-data", "0");
	CHECK_EQUAL(error(path), "The recording is empty");
	// Opening a folder works, but reading from it fails as it would with a broken disk
	std::filesystem::create_directory(folder.Path() / "folder.sigmf-meta");
	CHECK_EQUAL(error(folder.Path() / "folder.sigmf-meta"), "The metadata file can't be read");
}

TEST(CapturesBehindTheEndAreDropped)
{
	const test::TemporaryFolder folder;
	const auto path = folder.Write("a.sigmf-meta", R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1,
		"core:trailing_bytes": 2}, "captures": [{"core:sample_start": 0}, {"core:sample_start": 3}]})");
	folder.Write("a.sigmf-data", "01234567");
	const auto reader = io::SigMfReader::Open(path);
	CHECK_EQUAL(reader->SampleCount(), 3u);
	CHECK_EQUAL(reader->Metadata().captures.size(), 1u);
}

TEST(WrongMetadataCanBeCorrected)
{
	const test::TemporaryFolder folder;
	const auto path = folder.Write("a.sigmf-meta", R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1,
		"core:trailing_bytes": 2}, "captures": [{"core:sample_start": 0}, {"core:sample_start": 3}]})");
	folder.Write("a.sigmf-data", "0123456789");
	auto reader = io::SigMfReader::Open(path);
	CHECK_EQUAL(reader->SampleCount(), 4u);
	io::SigMfMetadata metadata = reader->Metadata();
	metadata.format = dsp::SampleFormat::Ci16;
	metadata.sampleRate = 5;
	reader->Reinterpret(metadata);
	CHECK_EQUAL(reader->SampleCount(), 2u);
	CHECK_EQUAL(reader->Metadata().sampleRate, 5.0);
	CHECK_EQUAL(reader->Metadata().captures.size(), 1u);
	std::array<std::byte, 4> sample{};
	CHECK(reader->Read(1, sample));
	CHECK(sample[0] == std::byte{'4'});

	// The first capture gives the frequency, so it stays even without any sample
	metadata.format = dsp::SampleFormat::Cf32;
	metadata.trailingBytes = 4;
	reader->Reinterpret(metadata);
	CHECK_EQUAL(reader->SampleCount(), 0u);
	CHECK_EQUAL(reader->Metadata().captures.size(), 1u);
}

TEST(FileLargerThan4Gigabytes)
{
	const test::TemporaryFolder folder;
	const auto path = folder.Write("a.sigmf-meta", kMinimal);
	const auto dataPath = folder.Write("a.sigmf-data", "");
	constexpr uint64_t kSize = 5'000'000'000;
	// Sparse: takes up no space on the disk
	std::filesystem::resize_file(dataPath, kSize);
	std::ofstream(dataPath, std::ios::binary | std::ios::app) << "end!";

	auto reader = io::SigMfReader::Open(path);
	CHECK(reader.has_value());
	CHECK_EQUAL(reader->SampleCount(), kSize / 2 + 2);
	std::array<std::byte, 4> bytes;
	CHECK(reader->Read(kSize / 2, bytes));
	CHECK(bytes[0] == std::byte('e'));
	CHECK(bytes[3] == std::byte('!'));
	CHECK(reader->Read(0, bytes));
	CHECK(bytes[0] == std::byte(0));
}
