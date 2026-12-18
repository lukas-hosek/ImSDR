// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SigMfMetadata.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>

#include <glaze/glaze.hpp>

namespace io
{

// What a damaged file may say must neither exhaust the memory nor the precision of a double
constexpr double kLowestSampleRate = 1;
constexpr double kHighestSampleRate = 100e6;
constexpr double kHighestFrequency = 1e12;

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

// ISO 8601 as SigMF prescribes it: "2026-01-31T12:34:56.123456Z", with any number of decimals.
// std::chrono::parse() doesn't exist in GCC 13.
static std::optional<std::chrono::system_clock::time_point> ParseDateTime(std::string_view text)
{
	constexpr std::string_view kPattern = "0000-00-00T00:00:00";
	if (text.size() < kPattern.size() + 1 || text.back() != 'Z')
		return std::nullopt;
	for (size_t i = 0; i < kPattern.size(); ++i)
	{
		const bool isDigit = text[i] >= '0' && text[i] <= '9';
		if (kPattern[i] == '0' ? !isDigit : text[i] != kPattern[i])
			return std::nullopt;
	}
	const auto number = [text](size_t position, size_t length)
	{
		int value = 0;
		std::from_chars(text.data() + position, text.data() + position + length, value);
		return value;
	};

	double fraction = 0;
	const std::string_view decimals = text.substr(kPattern.size(), text.size() - kPattern.size() - 1);
	if (!decimals.empty())
	{
		const auto result = std::from_chars(decimals.data(), decimals.data() + decimals.size(), fraction,
			std::chars_format::fixed);
		if (decimals[0] != '.' || result.ec != std::errc() || result.ptr != decimals.data() + decimals.size())
			return std::nullopt;
	}

	using namespace std::chrono;
	const year_month_day date(year(number(0, 4)), month(number(5, 2)), day(number(8, 2)));
	// system_clock can't hold years that are far away
	if (!date.ok() || date.year() < 1900y || date.year() > 2200y)
		return std::nullopt;
	if (number(11, 2) > 23 || number(14, 2) > 59 || number(17, 2) > 60)
		return std::nullopt;
	return sys_days(date) + hours(number(11, 2)) + minutes(number(14, 2)) + seconds(number(17, 2))
		+ round<system_clock::duration>(duration<double>(fraction));
}

std::expected<SigMfMetadata, std::string> ParseSigMfMetadata(std::string_view json)
{
	SigMfJson file;
	constexpr glz::opts kOptions = {.null_terminated = false, .error_on_unknown_keys = false};
	if (const glz::error_ctx error = glz::read<kOptions>(file, json))
		return std::unexpected("The metadata file is damaged");

	SigMfMetadata metadata;
	const std::optional<dsp::SampleFormat> format = ParseDataType(file.global.dataType);
	if (!format)
	{
		if (file.global.dataType.empty())
			return std::unexpected("The metadata doesn't say what type the samples have");
		return std::unexpected(std::format("Samples of type {} aren't supported", file.global.dataType));
	}
	metadata.format = *format;

	metadata.sampleRate = file.global.sampleRate.value_or(0);
	if (!std::isfinite(metadata.sampleRate) || metadata.sampleRate <= 0)
		return std::unexpected("The metadata has no sample rate");
	if (metadata.sampleRate < kLowestSampleRate || metadata.sampleRate > kHighestSampleRate)
		return std::unexpected(std::format("A sample rate of {} isn't supported", metadata.sampleRate));
	if (file.global.channelCount.value_or(1) != 1)
		return std::unexpected("Recordings with several channels aren't supported");
	metadata.trailingBytes = file.global.trailingBytes.value_or(0);
	metadata.description = file.global.description.value_or("");
	metadata.hardware = file.global.hardware.value_or("");

	for (const SigMfCaptureJson& capture : file.captures)
	{
		if (capture.headerBytes.value_or(0) != 0)
			return std::unexpected("Recordings with headers between the samples aren't supported");
		// Also if it isn't a number
		if (!(std::abs(capture.frequency.value_or(0)) <= kHighestFrequency))
			return std::unexpected("The metadata has an impossible frequency");
		metadata.captures.push_back({
			.firstSample = capture.sampleStart,
			.frequency = capture.frequency.value_or(0),
			.time = capture.dateTime ? ParseDateTime(*capture.dateTime) : std::nullopt,
			.globalIndex = capture.globalIndex,
		});
	}
	std::ranges::stable_sort(metadata.captures, {}, &SigMfCapture::firstSample);
	if (metadata.captures.empty())
		metadata.captures.emplace_back();
	else if (metadata.captures[0].firstSample != 0)
		// The samples before it have no description. The same frequency is the best guess.
		metadata.captures.insert(metadata.captures.begin(), {.frequency = metadata.captures[0].frequency});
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
