// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace io
{

// All of a file, as long as it has no more than 32 MB, in case it is something else. name is what the errors call it,
// such as "The metadata file".
std::expected<std::string, std::string> ReadTextFile(const std::filesystem::path& path, std::string_view name);

// Through a second file that then takes its place, so that the file is never half written
std::expected<void, std::string> ReplaceTextFile(const std::filesystem::path& path, std::string_view text);

} // namespace io
