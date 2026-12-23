// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SatDumpName.hpp"

#include "io/DateTime.hpp"
#include "io/SigMfMetadata.hpp"

#include <charconv>
#include <limits>

namespace io
{

constexpr std::string_view kDecimalDigits = "0123456789";

// Infinite if it has too many digits for a double
static double ParseWholeNumber(std::string_view digits)
{
	double value = std::numeric_limits<double>::infinity();
	std::from_chars(digits.data(), digits.data() + digits.size(), value, std::chars_format::fixed);
	return value;
}

// The time at the end of the text
static std::optional<std::chrono::system_clock::time_point> ParseTimeAtEnd(std::string_view text)
{
	// The milliseconds are an option of SatDump, which rounds them up to 1000 too
	constexpr std::string_view kPatterns[] = {
		"0000-00-00_00-00-00_", "0000-00-00_00-00-00-000_", "0000-00-00_00-00-00-0000_"};
	constexpr size_t kMillisecondsStart = kPatterns[0].size();
	for (const std::string_view pattern : kPatterns)
	{
		if (text.size() < pattern.size())
			break;
		const std::string_view end = text.substr(text.size() - pattern.size());
		const auto time = ParseDateTime(end, pattern);
		if (!time)
			continue;
		if (pattern.size() == kMillisecondsStart)
			return *time;
		const std::string_view digits = end.substr(kMillisecondsStart, end.size() - kMillisecondsStart - 1);
		return *time + std::chrono::milliseconds(static_cast<int>(ParseWholeNumber(digits)));
	}
	return std::nullopt;
}

std::optional<SatDumpName> ParseSatDumpName(std::string_view fileName)
{
	constexpr std::string_view kRateUnit = "SPS_";
	for (size_t unit = fileName.find(kRateUnit); unit != fileName.npos; unit = fileName.find(kRateUnit, unit + 1))
	{
		// find_last_not_of() returns npos, which is -1, if there are only digits
		const size_t rateStart = fileName.substr(0, unit).find_last_not_of(kDecimalDigits) + 1;
		const std::string_view rate = fileName.substr(rateStart, unit - rateStart);
		const std::string_view rest = fileName.substr(unit + kRateUnit.size());
		const std::string_view frequency = rest.substr(0, rest.find_first_not_of(kDecimalDigits));
		if (rate.empty() || frequency.empty() || !rest.substr(frequency.size()).starts_with("Hz"))
			continue;

		const SatDumpName name = {.sampleRate = ParseWholeNumber(rate),
			.centerFrequency = ParseWholeNumber(frequency),
			.time = ParseTimeAtEnd(fileName.substr(0, rateStart))};
		if (!IsPossibleSampleRate(name.sampleRate) || !IsPossibleFrequency(name.centerFrequency))
			return std::nullopt;
		return name;
	}
	return std::nullopt;
}

} // namespace io
