// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SatDumpName.hpp"

#include "io/DateTime.hpp"
#include "io/SigMfMetadata.hpp"

#include <charconv>
#include <limits>
#include <regex>

namespace io
{

// Infinite if it has too many digits for a double
static double ParseWholeNumber(const std::csub_match& digits)
{
	double value = std::numeric_limits<double>::infinity();
	std::from_chars(digits.first, digits.second, value, std::chars_format::fixed);
	return value;
}

std::optional<SatDumpName> ParseSatDumpName(std::string_view fileName)
{
	// The milliseconds are an option of SatDump, which rounds them up to 1000 too
	static const std::regex kPattern(
		R"((?:(\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d)(?:-(\d{3,4}))?_)?(\d+)SPS_(\d+)Hz)", std::regex::optimize);
	std::cmatch match;
	if (!std::regex_search(fileName.data(), fileName.data() + fileName.size(), match, kPattern))
		return std::nullopt;

	SatDumpName name = {.sampleRate = ParseWholeNumber(match[3]), .centerFrequency = ParseWholeNumber(match[4])};
	if (!IsPossibleSampleRate(name.sampleRate) || !IsPossibleFrequency(name.centerFrequency))
		return std::nullopt;
	if (match[1].matched)
	{
		name.time = ParseDateTime({match[1].first, match[1].second}, "0000-00-00_00-00-00");
		if (name.time && match[2].matched)
			*name.time += std::chrono::milliseconds(static_cast<int>(ParseWholeNumber(match[2])));
	}
	return name;
}

} // namespace io
