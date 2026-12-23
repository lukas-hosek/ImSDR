// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/BasebandReader.hpp"
#include "io/SatDumpName.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <array>

using namespace std::chrono_literals;
using namespace std::string_literals;

constexpr std::string_view kMinimal = R"({"global": {"core:datatype": "ci8", "core:sample_rate": 2000000}})";

constexpr const char* kSatDumpName = "2026-04-18_08-42-10_6000000SPS_1701300000Hz";
constexpr auto kSatDumpTime = std::chrono::sys_days(std::chrono::April / 18 / 2026) + 8h + 42min + 10s;

static std::string OpenError(const std::filesystem::path& path)
{
	const auto reader = io::BasebandReader::Open(path);
	return reader ? "" : reader.error();
}

// Metadata whose first segment starts at 0. Empty values are left out.
static std::string MakeMetadata(std::string_view dataType, std::string_view sampleRate, std::string_view frequency)
{
	std::string global;
	if (!dataType.empty())
		global += std::format(R"("core:datatype": "{}", )", dataType);
	if (!sampleRate.empty())
		global += std::format(R"("core:sample_rate": {}, )", sampleRate);
	return std::format(R"({{"global": {{{}"core:version": "1.2.0"}}, "captures": [{{{}"core:sample_start": 0}}]}})",
		global, frequency.empty() ? "" : std::format(R"("core:frequency": {}, )", frequency));
}

static void CheckValues(const io::SigMfMetadata& metadata, io::MetadataOrigin origin, dsp::SampleFormat format,
	double sampleRate, double frequency)
{
	CHECK(metadata.origin == origin);
	CHECK(metadata.format == format);
	CHECK_EQUAL(metadata.sampleRate, sampleRate);
	CHECK_EQUAL(metadata.captures.at(0).frequency, frequency);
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
	CheckValues(*metadata, io::MetadataOrigin::Metadata, dsp::SampleFormat::Ci16, 2.4e6, 100e6);
	CHECK_EQUAL(metadata->description, "Café");
	CHECK_EQUAL(metadata->hardware, "HackRF One");
	CHECK_EQUAL(metadata->captures.size(), 2u);
	const auto expectedTime = std::chrono::sys_days(std::chrono::year_month_day(2026y, std::chrono::March, 1d))
		+ 12h + 34min + 56s + 500ms;
	CHECK(metadata->captures[0].time == expectedTime);
	CHECK(!metadata->captures[0].globalIndex);
	CHECK_EQUAL(metadata->captures[1].firstSample, 5000u);
	CHECK(metadata->captures[1].globalIndex == 9000u);
	CHECK(!metadata->captures[1].time);
}

// One missing value makes all of it a guess, but those that are there are kept
TEST(MissingValuesAreGuessed)
{
	using enum dsp::SampleFormat;
	const auto check = [](std::string_view json, dsp::SampleFormat format, double sampleRate, double frequency)
	{
		const auto metadata = io::ParseSigMfMetadata(json);
		CHECK(metadata.has_value());
		CheckValues(*metadata, io::MetadataOrigin::Guess, format, sampleRate, frequency);
		CHECK_EQUAL(metadata->captures.size(), 1u);
		CHECK_EQUAL(metadata->captures[0].firstSample, 0u);
	};
	check("{}", Ci16, 1e6, 0);
	check(kMinimal, Ci8, 2e6, 0);
	check(MakeMetadata("", "2e6", "98e6"), Ci16, 2e6, 98e6);
	check(MakeMetadata("cu8", "", "98e6"), Cu8, 1e6, 98e6);
	check(MakeMetadata("cf32_le", "2e6", ""), Cf32, 2e6, 0);
	CHECK(io::ParseSigMfMetadata("{}", Cu8)->format == Cu8);
	CHECK(io::ParseSigMfMetadata(kMinimal, Cu8)->format == Ci8);

	// As good as missing
	for (const std::string_view rate : {"0", "-5", "0.5"})
		check(MakeMetadata("ci8", rate, "98e6"), Ci8, 1e6, 98e6);
	for (const std::string_view frequency : {"1e25", "-1e25"})
		check(MakeMetadata("ci8", "2e6", frequency), Ci8, 2e6, 0);

	// The player uses the first frequency for the whole file
	const auto later = io::ParseSigMfMetadata(R"({"global": {"core:datatype": "ci8", "core:sample_rate": 2e6},
		"captures": [{"core:sample_start": 0}, {"core:sample_start": 10, "core:frequency": 98e6}]})");
	CheckValues(*later, io::MetadataOrigin::Guess, Ci8, 2e6, 0);
}

TEST(FileThatStartsBeforeItsFirstSegment)
{
	const auto metadata = io::ParseSigMfMetadata(R"({"global": {"core:datatype": "cu8", "core:sample_rate": 1},
		"captures": [{"core:sample_start": 10, "core:frequency": 98e6, "core:datetime": "2026-03-01T12:34:56Z"}]})");
	CheckValues(*metadata, io::MetadataOrigin::Metadata, dsp::SampleFormat::Cu8, 1, 98e6);
	CHECK_EQUAL(metadata->captures.size(), 2u);
	CHECK_EQUAL(metadata->captures[0].firstSample, 0u);
	CHECK(!metadata->captures[0].time);
}

TEST(DamagedMetadata)
{
	for (const std::string_view json : {"", "not JSON", R"({"global": {"core:datatype": 8}})"})
	{
		const auto metadata = io::ParseSigMfMetadata(json);
		CHECK(!metadata.has_value());
		CHECK_EQUAL(metadata.error().text, "The metadata file is damaged");
		CHECK(!metadata.error().isUnsupported);
	}
}

TEST(SamplesThatImSdrCannotPlay)
{
	const auto error = [](std::string_view json)
	{
		const auto metadata = io::ParseSigMfMetadata(json);
		CHECK(!metadata.has_value());
		CHECK(metadata.error().isUnsupported);
		return metadata.error().text;
	};
	CHECK_EQUAL(error(MakeMetadata("rf32_le", "1e6", "98e6")),
		"It has real samples (rf32_le), without I and Q. ImSDR only plays IQ.");
	CHECK_EQUAL(error(MakeMetadata("ci32_le", "1e6", "98e6")),
		"Its samples are of type ci32_le. ImSDR plays ci8, cu8, ci16_le and cf32_le.");
	for (const std::string_view dataType : {"cf64_le", "ci16_be", "cf32_be", "cu16_le"})
		CHECK(error(MakeMetadata(dataType, "1e6", "98e6")).contains(std::format("of type {}.", dataType)));
	// Also without the other values
	CHECK(!error(MakeMetadata("ci32_le", "", "")).empty());
	CHECK(error(MakeMetadata(std::string(1'000'000, 'x'), "", "")).size() < 100);
	CHECK_EQUAL(error(R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1e6, "core:num_channels": 2}})"),
		"It has 2 channels. ImSDR plays recordings with one.");
	CHECK_EQUAL(error(R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1e6},
		"captures": [{"core:sample_start": 0}, {"core:sample_start": 10, "core:header_bytes": 16}]})"),
		"It has headers between its samples, which ImSDR can't skip.");
	CHECK_EQUAL(error(MakeMetadata("ci8", "250e6", "98e6")),
		"Its sample rate of 250 MS/s is too high. ImSDR plays up to 100 MS/s.");
	CHECK(io::ParseSigMfMetadata(MakeMetadata("ci8", "100e6", "98e6")).has_value());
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

TEST(CutOffMetadataIsDamaged)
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
		auto reader = io::BasebandReader::Open(path);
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

TEST(FilesThatAreRefused)
{
	const test::TemporaryFolder folder;
	CHECK_EQUAL(OpenError(folder.Write("a.ziq", "0123")),
		"ImSDR doesn't play .ziq files. It plays SigMF, and raw IQ as .cs8, .cu8, .cs16 or .cf32.");
	CHECK_EQUAL(OpenError(folder.Write("a", "0123")),
		"The name of the file has no extension. ImSDR plays SigMF, and raw IQ as .cs8, .cu8, .cs16 or .cf32.");
	for (const char* const name : {"a.wav", "a.cs32", "a.sigmf", "a.cs8.gz"})
		CHECK(OpenError(folder.Write(name, "0123")).starts_with("ImSDR doesn't play "));

	const auto metaPath = folder.Write("band 7.sigmf-meta", kMinimal);
	CHECK_EQUAL(OpenError(metaPath), "The file with its samples, band 7.sigmf-data, can't be opened.");
	CHECK_EQUAL(OpenError(folder.Path() / "band 7.sigmf-data"), "The file can't be opened.");
	CHECK_EQUAL(OpenError(folder.Path() / "missing.cs8"), "The file can't be opened.");
	std::filesystem::create_directory(folder.Path() / "folder.cs8");
	CHECK_EQUAL(OpenError(folder.Path() / "folder.cs8"), "The file can't be opened.");

	folder.Write("band 7.sigmf-data", "0");
	CHECK_EQUAL(OpenError(metaPath), "It has no samples.");
	CHECK_EQUAL(OpenError(folder.Write("a.cf32", "0123456")), "It has no samples.");
	CHECK_EQUAL(OpenError(folder.Write("a.cs8", "")), "It has no samples.");
}

// Nothing else may take the place of what the metadata says, not even the right name
TEST(UnsupportedMetadataIsRefusedForEveryFile)
{
	const test::TemporaryFolder folder;
	const std::string json = MakeMetadata("ci32_le", "1e6", "98e6");
	for (const std::string& name : {"a"s, std::string(kSatDumpName)})
	{
		const auto metaPath = folder.Write(name + ".sigmf-meta", json);
		for (const char* const extension : {".sigmf-data", ".cs8"})
			CHECK(OpenError(folder.Write(name + extension, "01234567")).starts_with("Its samples are of type ci32_le."));
		CHECK(OpenError(metaPath).starts_with("Its samples are of type ci32_le."));
	}
}

TEST(SigMfWithBadMetadataIsAGuess)
{
	const test::TemporaryFolder folder;
	const auto dataPath = folder.Write("a.sigmf-data", "01234567");
	const auto metaPath = folder.Path() / "a.sigmf-meta";
	const auto check = [](const std::filesystem::path& path, std::string_view problem)
	{
		const auto reader = io::BasebandReader::Open(path);
		CHECK(reader.has_value());
		CheckValues(reader->Metadata(), io::MetadataOrigin::Guess, dsp::SampleFormat::Ci16, 1e6, 0);
		CHECK_EQUAL(reader->SampleCount(), 2u);
		CHECK_EQUAL(reader->MetadataProblem(), problem);
	};
	check(dataPath, "The metadata file can't be opened");
	check(metaPath, "The metadata file can't be opened");
	folder.Write("a.sigmf-meta", kMinimal.substr(0, 20));
	check(dataPath, "The metadata file is damaged");
	check(metaPath, "The metadata file is damaged");
	// Metadata that says nothing isn't damaged
	folder.Write("a.sigmf-meta", "{}");
	check(dataPath, "");
	// Opening a folder works, but reading from it fails as it would with a broken disk
	std::filesystem::remove(metaPath);
	std::filesystem::create_directory(metaPath);
	check(dataPath, "The metadata file can't be read");
}

TEST(RawFiles)
{
	using enum dsp::SampleFormat;
	struct Case
	{
		const char* extension;
		dsp::SampleFormat format;
	};
	const test::TemporaryFolder folder;
	for (const Case& item : std::array<Case, 8>{{{".cs8", Ci8}, {".cu8", Cu8}, {".cs16", Ci16}, {".cf32", Cf32},
		{".s8", Ci8}, {".u8", Cu8}, {".s16", Ci16}, {".f32", Cf32}}})
	{
		const std::string bytes = "0123456789abcdef";
		const auto named = io::BasebandReader::Open(folder.Write(std::string(kSatDumpName) + item.extension, bytes));
		CHECK(named.has_value());
		CheckValues(named->Metadata(), io::MetadataOrigin::FileName, item.format, 6e6, 1701.3e6);
		CHECK(named->Metadata().captures[0].time == kSatDumpTime);
		CHECK_EQUAL(named->MetadataProblem(), "");
		CHECK_EQUAL(named->SampleCount(), 16u / static_cast<uint64_t>(dsp::BytesPerSample(item.format)));

		const auto guessed = io::BasebandReader::Open(folder.Write("pass"s + item.extension, bytes));
		CHECK(guessed.has_value());
		CheckValues(guessed->Metadata(), io::MetadataOrigin::Guess, item.format, 1e6, 0);
		CHECK(!guessed->Metadata().captures[0].time);
		CHECK_EQUAL(guessed->MetadataProblem(), "");
	}
	CHECK_EQUAL(OpenError(folder.Write("250000000SPS_98000000Hz.cs8", "0123")),
		"Its sample rate of 250 MS/s is too high. ImSDR plays up to 100 MS/s.");
}

TEST(MetadataBesideARawFile)
{
	const test::TemporaryFolder folder;
	const auto open = [&folder](const std::string& name, std::string_view json)
	{
		folder.Write(name + ".sigmf-meta", json);
		auto reader = io::BasebandReader::Open(folder.Write(name + ".cs8", "01234567"));
		CHECK(reader.has_value());
		return std::move(*reader);
	};
	// It comes before the name and the extension
	CheckValues(open(kSatDumpName, MakeMetadata("cu8", "2e6", "98e6")).Metadata(), io::MetadataOrigin::Metadata,
		dsp::SampleFormat::Cu8, 2e6, 98e6);

	// If one value is missing, the name gives all of them, and the rest of the metadata stays
	const io::BasebandReader named = open(kSatDumpName, R"({"global": {"core:datatype": "cu8", "core:sample_rate": 2e6,
		"core:description": "Dish"}, "captures": [{"core:sample_start": 0, "core:datetime": "2026-03-01T00:00:00Z"},
		{"core:sample_start": 2}]})");
	CheckValues(named.Metadata(), io::MetadataOrigin::FileName, dsp::SampleFormat::Ci8, 6e6, 1701.3e6);
	CHECK_EQUAL(named.Metadata().description, "Dish");
	CHECK_EQUAL(named.Metadata().captures.size(), 2u);
	CHECK_EQUAL(named.Metadata().captures[1].frequency, 1701.3e6);
	CHECK(named.Metadata().captures[0].time == std::chrono::sys_days(std::chrono::March / 1 / 2026));

	// A name that says nothing leaves what the metadata has
	CheckValues(open("pass", MakeMetadata("cu8", "2e6", "")).Metadata(), io::MetadataOrigin::Guess,
		dsp::SampleFormat::Cu8, 2e6, 0);
	CheckValues(open("pass", MakeMetadata("", "2e6", "")).Metadata(), io::MetadataOrigin::Guess,
		dsp::SampleFormat::Ci8, 2e6, 0);

	const io::BasebandReader damaged = open(kSatDumpName, "{");
	CheckValues(damaged.Metadata(), io::MetadataOrigin::FileName, dsp::SampleFormat::Ci8, 6e6, 1701.3e6);
	CHECK_EQUAL(damaged.MetadataProblem(), "The metadata file is damaged");
}

TEST(NamesOfSatDump)
{
	const auto check = [](std::string_view fileName, double sampleRate, double frequency,
		std::optional<std::chrono::system_clock::time_point> time)
	{
		const auto name = io::ParseSatDumpName(fileName);
		CHECK(name.has_value());
		CHECK_EQUAL(name->sampleRate, sampleRate);
		CHECK_EQUAL(name->centerFrequency, frequency);
		CHECK(name->time == time);
	};
	check("2026-04-18_08-42-10_6000000SPS_1701300000Hz.cs8", 6e6, 1701.3e6, kSatDumpTime);
	check("2026-04-18_08-42-10-007_6000000SPS_1701300000Hz.cf32", 6e6, 1701.3e6, kSatDumpTime + 7ms);
	check("2026-04-18_08-42-10-1000_6000000SPS_1701300000Hz.cf32", 6e6, 1701.3e6, kSatDumpTime + 1s);
	check("Dish 2026-04-18_08-42-10_6000000SPS_1701300000Hz (copy).cs8", 6e6, 1701.3e6, kSatDumpTime);
	check("metop_6000000SPS_1701300000Hz.cs16", 6e6, 1701.3e6, {});
	check("6000000SPS_1701300000Hz", 6e6, 1701.3e6, {});
	check("1SPS_0Hz", 1, 0, {});
	check("250000000SPS_1000000000000Hz", 250e6, 1e12, {});
	check("xSPS_6000000SPS_1701300000Hz", 6e6, 1701.3e6, {});
	// Only right before the rate, and only a time that exists
	check("2026-04-18_08-42-10_metop_6000000SPS_1701300000Hz", 6e6, 1701.3e6, {});
	check("2026-04-18_6000000SPS_1701300000Hz", 6e6, 1701.3e6, {});
	check("2026-13-18_08-42-10_6000000SPS_1701300000Hz", 6e6, 1701.3e6, {});
	check("2026-02-30_08-42-10-500_6000000SPS_1701300000Hz", 6e6, 1701.3e6, {});
	check("2026-04-18_24-42-10_6000000SPS_1701300000Hz", 6e6, 1701.3e6, {});

	const std::string digits(400, '9');
	for (const std::string& name : {""s, "pass.cs8"s, "2026-04-18_08-42-10.cs8"s, "0SPS_1701300000Hz"s,
		"6000000SPS_1000000000001Hz"s, "6000000SPS_" + digits + "Hz", "SPS_1701300000Hz"s, "6000000SPS_Hz"s,
		"6000000SPS1701300000Hz"s, "-SPS_-Hz"s})
		CHECK(!io::ParseSatDumpName(name).has_value());
	CHECK(io::ParseSatDumpName(digits + "SPS_98000000Hz")->sampleRate > io::kHighestSampleRate);

	const std::string_view whole = "2026-04-18_08-42-10_6000000SPS_1701300000Hz";
	for (size_t length = 0; length < whole.size(); ++length)
		CHECK(!io::ParseSatDumpName(whole.substr(0, length)).has_value());
}

TEST(CapturesBehindTheEndAreDropped)
{
	const test::TemporaryFolder folder;
	const auto path = folder.Write("a.sigmf-meta", R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1,
		"core:trailing_bytes": 2}, "captures": [{"core:sample_start": 0}, {"core:sample_start": 3}]})");
	folder.Write("a.sigmf-data", "01234567");
	const auto reader = io::BasebandReader::Open(path);
	CHECK_EQUAL(reader->SampleCount(), 3u);
	CHECK_EQUAL(reader->Metadata().captures.size(), 1u);
}

TEST(WrongMetadataCanBeCorrected)
{
	const test::TemporaryFolder folder;
	const auto path = folder.Write("a.sigmf-meta", R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1,
		"core:trailing_bytes": 2}, "captures": [{"core:sample_start": 0}, {"core:sample_start": 3}]})");
	folder.Write("a.sigmf-data", "0123456789");
	auto reader = io::BasebandReader::Open(path);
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

	auto reader = io::BasebandReader::Open(path);
	CHECK(reader.has_value());
	CHECK_EQUAL(reader->SampleCount(), kSize / 2 + 2);
	std::array<std::byte, 4> bytes;
	CHECK(reader->Read(kSize / 2, bytes));
	CHECK(bytes[0] == std::byte('e'));
	CHECK(bytes[3] == std::byte('!'));
	CHECK(reader->Read(0, bytes));
	CHECK(bytes[0] == std::byte(0));
}
