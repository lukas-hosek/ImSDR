// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace base
{

// For text on the screen, in files and for other libraries: UTF-8 with forward slashes, on every system.
// path::string() has the system's own encoding instead.
inline std::string ToUtf8(const std::filesystem::path& path)
{
	const std::u8string text = path.generic_u8string();
	return {text.begin(), text.end()};
}

inline std::filesystem::path PathFromUtf8(std::string_view text)
{
	return {std::u8string(text.begin(), text.end())};
}

} // namespace base
