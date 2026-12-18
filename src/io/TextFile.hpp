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
// The same for a file that ImSDR keeps for itself, whose folder doesn't exist at the first start
std::expected<void, std::string> ReplaceOwnFile(const std::filesystem::path& path, std::string_view text);

// "name.broken" beside it, for one that couldn't be read completely: the next ReplaceTextFile() would lose the rest of
// it. Returns where the copy is, empty if it can't be made.
std::filesystem::path KeepBrokenCopy(const std::filesystem::path& path);

} // namespace io
