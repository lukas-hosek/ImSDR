// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/RecordingName.hpp"

#include "base/FrequencyText.hpp"

#include <format>

namespace io
{

// To a thousandth, without the zeros at the end: "500", "2.5"
static std::string FormatNameNumber(double value)
{
	std::string text = std::format("{:.3f}", value);
	text.erase(text.find_last_not_of('0') + 1);
	if (text.back() == '.')
		text.pop_back();
	return text;
}

static std::string FormatNameRate(double sampleRate)
{
	if (sampleRate >= 1e6)
		return FormatNameNumber(sampleRate / 1e6) + "M";
	if (sampleRate >= 1e3)
		return FormatNameNumber(sampleRate / 1e3) + "k";
	return FormatNameNumber(sampleRate);
}

// Windows forbids the most, and Linux only "/"
static bool IsForbiddenInFileName(char character)
{
	return static_cast<unsigned char>(character) < 0x20 || std::string_view(R"(<>:"/\|?*)").contains(character);
}

std::string ExpandRecordingName(std::string_view pattern, const RecordingNameFields& fields)
{
	const auto time = std::chrono::floor<std::chrono::seconds>(fields.time);
	std::string name;
	while (!pattern.empty())
	{
		const size_t end = pattern.starts_with('{') ? pattern.find('}') : std::string_view::npos;
		const std::string_view field = end == std::string_view::npos ? "" : pattern.substr(0, end + 1);
		if (field == "{date}")
			name += std::format("{:%Y-%m-%d}", time);
		else if (field == "{time}")
			name += std::format("{:%H-%M-%S} UTC", time);
		else if (field == "{freq}")
			name += base::MegahertzText(fields.centerFrequency);
		else if (field == "{rate}")
			name += FormatNameRate(fields.sampleRate);
		else if (field == "{label}" && !fields.label.empty())
			name += fields.label;
		else if (field == "{mode}" && !fields.mode.empty())
			name += fields.mode;
		else if (field == "{format}" && !fields.format.empty())
			name += fields.format;
		else
		{
			name += pattern[0];
			pattern.remove_prefix(1);
			continue;
		}
		pattern.remove_prefix(field.size());
	}

	for (char& character : name)
		if (IsForbiddenInFileName(character))
			character = '_';
	// Windows drops them from the end of a name
	name.erase(name.find_last_not_of(". ") + 1);
	if (name.empty())
		return "Recording";
	return name;
}

} // namespace io
