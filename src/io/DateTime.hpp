// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <chrono>
#include <optional>
#include <string_view>

namespace io
{

// A date and a time in the order of ISO 8601, with any separators. The pattern has a 0 for each digit, such as
// "0000-00-00T00:00:00", and the text must match all of it. std::chrono::parse() doesn't exist in GCC 13.
std::optional<std::chrono::sys_seconds> ParseDateTime(std::string_view text, std::string_view pattern);

} // namespace io
