// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/RecordingText.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace modules
{

std::string RecordingTimeText(double seconds)
{
	const int64_t whole = static_cast<int64_t>(std::floor(std::max(seconds, 0.0)));
	if (whole < 3600)
		return std::format("{:02}:{:02}", whole / 60, whole % 60);
	return std::format("{}:{:02}:{:02}", whole / 3600, whole / 60 % 60, whole % 60);
}

std::string ByteCountText(uint64_t bytes)
{
	constexpr std::array<const char*, 5> kUnits = {"B", "kB", "MB", "GB", "TB"};
	double value = static_cast<double>(bytes);
	size_t unit = 0;
	while (value >= 999.5 && unit + 1 < kUnits.size())
	{
		value /= 1000;
		++unit;
	}
	// One digit behind the point only where it says something
	return value < 99.95 && unit > 0 ? std::format("{:.1f} {}", value, kUnits[unit])
		: std::format("{:.0f} {}", value, kUnits[unit]);
}

std::string TimeLeftText(double seconds)
{
	if (!(seconds >= 60)) // also without a number
		return "under 1 min left";
	const double minutes = std::floor(seconds / 60);
	if (minutes < 60)
		return std::format("{:.0f} min left", minutes);
	if (minutes < 100 * 60)
		return std::format("{:.0f} h {:.0f} min left", std::floor(minutes / 60), std::fmod(minutes, 60));
	return "over 100 h left";
}

std::string LockText(std::string_view holder) { return std::format("Locked while {} records", holder); }

} // namespace modules
