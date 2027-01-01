// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/RecordingMacro.hpp"

#include "base/FrequencyText.hpp"
#include "modules/RecordingWriter.hpp"

#include <chrono>
#include <format>
#include <utility>

namespace modules
{

static std::chrono::sys_seconds WholeSeconds(const RecordingStart& start)
{
	return std::chrono::floor<std::chrono::seconds>(start.time);
}

// To a thousandth, without the zeros at the end: "500", "2.5"
static std::string FormatRateNumber(double value)
{
	std::string text = std::format("{:.3f}", value);
	text.erase(text.find_last_not_of('0') + 1);
	if (text.back() == '.')
		text.pop_back();
	return text;
}

static std::string FormatRate(double sampleRate)
{
	if (sampleRate >= 1e6)
		return FormatRateNumber(sampleRate / 1e6) + "M";
	if (sampleRate >= 1e3)
		return FormatRateNumber(sampleRate / 1e3) + "k";
	return FormatRateNumber(sampleRate);
}

std::vector<RecordingMacro> CommonRecordingMacros()
{
	// Without colons in the time, which Windows and FAT disks don't allow
	return {
		{"date", "date in UTC: 2026-12-13",
			[](const RecordingStart& start) { return std::format("{:%Y-%m-%d}", WholeSeconds(start)); }},
		{"time", "time in UTC: 08-30-15 UTC",
			[](const RecordingStart& start) { return std::format("{:%H-%M-%S} UTC", WholeSeconds(start)); }},
		{"year", "2026", [](const RecordingStart& start) { return std::format("{:%Y}", WholeSeconds(start)); }},
		{"month", "12", [](const RecordingStart& start) { return std::format("{:%m}", WholeSeconds(start)); }},
		{"day", "13", [](const RecordingStart& start) { return std::format("{:%d}", WholeSeconds(start)); }},
		{"freq", "centre frequency: 96.6 MHz",
			[](const RecordingStart& start) { return base::MegahertzText(start.centerFrequency); }},
	};
}

RecordingMacro MakeRateMacro(std::string help)
{
	return {"rate", std::move(help), [](const RecordingStart& start) { return FormatRate(start.sampleRate); }};
}

RecordingMacro MakeTextMacro(std::string name, std::string help, std::string value)
{
	return {std::move(name), std::move(help),
		[value = std::move(value)](const RecordingStart&) { return value; }};
}

} // namespace modules
