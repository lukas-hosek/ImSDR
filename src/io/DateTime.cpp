// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/DateTime.hpp"

#include <charconv>

namespace io
{

std::optional<std::chrono::sys_seconds> ParseDateTime(std::string_view text, std::string_view pattern)
{
	if (text.size() != pattern.size())
		return std::nullopt;
	for (size_t i = 0; i < pattern.size(); ++i)
	{
		const bool isDigit = text[i] >= '0' && text[i] <= '9';
		if (pattern[i] == '0' ? !isDigit : text[i] != pattern[i])
			return std::nullopt;
	}
	const auto number = [text](size_t position, size_t length)
	{
		int value = 0;
		std::from_chars(text.data() + position, text.data() + position + length, value);
		return value;
	};

	using namespace std::chrono;
	const year_month_day date(year(number(0, 4)), month(number(5, 2)), day(number(8, 2)));
	// system_clock can't hold years that are far away
	if (!date.ok() || date.year() < 1900y || date.year() > 2200y)
		return std::nullopt;
	if (number(11, 2) > 23 || number(14, 2) > 59 || number(17, 2) > 60)
		return std::nullopt;
	return sys_days(date) + hours(number(11, 2)) + minutes(number(14, 2)) + seconds(number(17, 2));
}

} // namespace io
