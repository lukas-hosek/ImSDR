// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SigMfMetadata.hpp"

#include "io/DateTime.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>

#include <glaze/glaze.hpp>

namespace io
{

// As in the file. What is missing there keeps these defaults, and what ImSDR doesn't use isn't listed.
struct SigMfGlobalJson
{
	std::string dataType;
	std::optional<double> sampleRate;
	std::optional<int> channelCount;
	std::optional<uint64_t> trailingBytes;
	std::optional<std::string> description;
	std::optional<std::string> hardware;
	std::optional<std::string> version;
	std::optional<std::string> recorder;
};

struct SigMfCaptureJson
{
	uint64_t sampleStart = 0;
	std::optional<double> frequency;
	std::optional<std::string> dateTime;
	std::optional<uint64_t> globalIndex;
	std::optional<uint64_t> headerBytes;
};

struct SigMfJson
{
	SigMfGlobalJson global;
	std::vector<SigMfCaptureJson> captures;
};

// SigMF requires the annotations, even when there are none
struct SigMfWriteJson
{
	SigMfGlobalJson global;
	std::vector<SigMfCaptureJson> captures;
	std::vector<int> annotations;
};

} // namespace io

template <>
struct glz::meta<io::SigMfGlobalJson>
{
	using T = io::SigMfGlobalJson;
	static constexpr auto value = object("core:datatype", &T::dataType, "core:sample_rate", &T::sampleRate,
		"core:num_channels", &T::channelCount, "core:trailing_bytes", &T::trailingBytes, "core:description",
		&T::description, "core:hw", &T::hardware, "core:version", &T::version, "core:recorder", &T::recorder);
};

template <>
struct glz::meta<io::SigMfCaptureJson>
{
	using T = io::SigMfCaptureJson;
	static constexpr auto value = object("core:sample_start", &T::sampleStart, "core:frequency", &T::frequency,
		"core:datetime", &T::dateTime, "core:global_index", &T::globalIndex, "core:header_bytes", &T::headerBytes);
};

namespace io
{

struct SigMfDataType
{
	dsp::SampleFormat format;
	std::string_view name;
};

constexpr std::array<SigMfDataType, 4> kSigMfDataTypes = {{
	{dsp::SampleFormat::Ci8, "ci8"},
	{dsp::SampleFormat::Cu8, "cu8"},
	{dsp::SampleFormat::Ci16, "ci16_le"},
	{dsp::SampleFormat::Cf32, "cf32_le"},
}};

static std::optional<dsp::SampleFormat> ParseDataType(std::string_view dataType)
{
	const auto found = std::ranges::find(kSigMfDataTypes, dataType, &SigMfDataType::name);
	if (found == kSigMfDataTypes.end())
		return std::nullopt;
	return found->format;
}

// ISO 8601 as SigMF prescribes it: "2026-01-31T12:34:56.123456Z", with any number of decimals
static std::optional<std::chrono::system_clock::time_point> ParseSigMfTime(std::string_view text)
{
	constexpr std::string_view kPattern = "0000-00-00T00:00:00";
	if (text.size() < kPattern.size() + 1 || text.back() != 'Z')
		return std::nullopt;
	const std::optional<std::chrono::sys_seconds> time = ParseDateTime(text.substr(0, kPattern.size()), kPattern);
	if (!time)
		return std::nullopt;

	double fraction = 0;
	const std::string_view decimals = text.substr(kPattern.size(), text.size() - kPattern.size() - 1);
	if (!decimals.empty())
	{
		const auto result = std::from_chars(decimals.data(), decimals.data() + decimals.size(), fraction,
			std::chars_format::fixed);
		if (decimals[0] != '.' || result.ec != std::errc() || result.ptr != decimals.data() + decimals.size())
			return std::nullopt;
	}
	return *time + std::chrono::round<std::chrono::system_clock::duration>(std::chrono::duration<double>(fraction));
}

std::string DescribeHighSampleRate(double sampleRate)
{
	return std::format("Its sample rate of {:g} MS/s is too high. ImSDR plays up to {:g} MS/s.", sampleRate / 1e6,
		kHighestSampleRate / 1e6);
}

bool IsPossibleSampleRate(double sampleRate)
{
	return sampleRate >= kLowestSampleRate;
}

bool IsPossibleFrequency(double frequency)
{
	// A double is exact enough up to there
	return std::abs(frequency) <= 1e12;
}

// Why ImSDR can't play the samples, for the user. Empty if it can.
static std::string DescribeObstacle(const SigMfJson& file)
{
	const std::string& dataType = file.global.dataType;
	if (!dataType.empty() && !ParseDataType(dataType))
	{
		// Cut off, as a damaged file can have a text of any length. All types that SigMF has are shorter.
		constexpr std::string_view kRealSamples =
			"It has real samples ({:.12}), without I and Q. ImSDR only plays IQ.";
		constexpr std::string_view kOtherType =
			"Its samples are of type {:.12}. ImSDR plays ci8, cu8, ci16_le and cf32_le.";
		return dataType[0] == 'r' ? std::format(kRealSamples, dataType) : std::format(kOtherType, dataType);
	}
	if (file.global.channelCount.value_or(1) != 1)
		return std::format("It has {} channels. ImSDR plays recordings with one.", *file.global.channelCount);
	if (std::ranges::any_of(file.captures,
		[](const SigMfCaptureJson& capture) { return capture.headerBytes.value_or(0) != 0; }))
		return "It has headers between its samples, which ImSDR can't skip.";
	if (file.global.sampleRate.value_or(0) > kHighestSampleRate)
		return DescribeHighSampleRate(*file.global.sampleRate);
	return {};
}

std::expected<SigMfMetadata, SigMfError> ParseSigMfMetadata(std::string_view json, dsp::SampleFormat guessedFormat)
{
	SigMfJson file;
	constexpr glz::opts kOptions = {.null_terminated = false, .error_on_unknown_keys = false};
	if (const glz::error_ctx error = glz::read<kOptions>(file, json))
		return std::unexpected(SigMfError{.text = "The metadata file is damaged"});
	if (std::string obstacle = DescribeObstacle(file); !obstacle.empty())
		return std::unexpected(SigMfError{.text = std::move(obstacle), .isUnsupported = true});

	SigMfMetadata metadata;
	const std::optional<dsp::SampleFormat> format = ParseDataType(file.global.dataType);
	metadata.format = format.value_or(guessedFormat);
	const bool hasSampleRate = IsPossibleSampleRate(file.global.sampleRate.value_or(0));
	if (hasSampleRate)
		metadata.sampleRate = *file.global.sampleRate;
	metadata.trailingBytes = file.global.trailingBytes.value_or(0);
	metadata.description = file.global.description.value_or("");
	metadata.hardware = file.global.hardware.value_or("");
	if (file.captures.empty())
		return metadata;

	std::ranges::stable_sort(file.captures, {}, &SigMfCaptureJson::sampleStart);
	metadata.captures.clear();
	for (const SigMfCaptureJson& capture : file.captures)
	{
		const double frequency = capture.frequency.value_or(0);
		metadata.captures.push_back({
			.firstSample = capture.sampleStart,
			.frequency = IsPossibleFrequency(frequency) ? frequency : 0,
			.time = capture.dateTime ? ParseSigMfTime(*capture.dateTime) : std::nullopt,
			.globalIndex = capture.globalIndex,
		});
	}
	// The samples before the first one have no description. The same frequency is the best guess.
	if (metadata.captures[0].firstSample != 0)
		metadata.captures.insert(metadata.captures.begin(), {.frequency = metadata.captures[0].frequency});
	const std::optional<double>& frequency = file.captures[0].frequency;
	if (format && hasSampleRate && frequency && IsPossibleFrequency(*frequency))
		metadata.origin = MetadataOrigin::Metadata;
	return metadata;
}

struct SigMfWriteOptions : glz::opts
{
	bool escape_control_characters = true;
};

// JSON allows nothing else, but the name of a file that was played can have any bytes
static std::string ToValidUtf8(std::string_view text)
{
	std::string valid;
	while (!text.empty())
	{
		const auto first = static_cast<unsigned char>(text[0]);
		const size_t length = first < 0xC0 ? 1 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
		const bool isValid = length <= text.size() && glz::validate_utf8(text.data(), length);
		valid += isValid ? text.substr(0, length) : "\uFFFD";
		text.remove_prefix(isValid ? length : 1);
	}
	return valid;
}

std::string FormatSigMfMetadata(const SigMfMetadata& metadata)
{
	SigMfWriteJson file;
	file.global.dataType = std::ranges::find(kSigMfDataTypes, metadata.format, &SigMfDataType::format)->name;
	file.global.sampleRate = metadata.sampleRate;
	file.global.version = "1.2.0";
	file.global.recorder = "ImSDR";
	if (!metadata.description.empty())
		file.global.description = ToValidUtf8(metadata.description);
	if (!metadata.hardware.empty())
		file.global.hardware = ToValidUtf8(metadata.hardware);
	for (const SigMfCapture& capture : metadata.captures)
	{
		file.captures.push_back({
			.sampleStart = capture.firstSample,
			.frequency = capture.frequency,
			.globalIndex = capture.globalIndex,
		});
		if (capture.time)
			file.captures.back().dateTime =
				std::format("{:%FT%T}Z", std::chrono::floor<std::chrono::microseconds>(*capture.time));
	}
	std::string json;
	static_cast<void>(glz::write<SigMfWriteOptions{{.prettify = true}}>(file, json));
	return json;
}

} // namespace io
