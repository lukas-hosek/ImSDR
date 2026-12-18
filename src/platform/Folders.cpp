// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Folders.hpp"

#include "base/Paths.hpp"

#include <SDL3/SDL_filesystem.h>

namespace platform
{

std::filesystem::path HomeFolder()
{
	const char* const home = SDL_GetUserFolder(SDL_FOLDER_HOME);
	// SDL ends it with a slash
	return home == nullptr ? std::filesystem::path() : base::PathFromUtf8(home).parent_path();
}

std::filesystem::path DefaultRecordingFolder()
{
	const std::filesystem::path home = HomeFolder();
	return (home.empty() ? std::filesystem::current_path() : home) / "ImSDR" / "Recordings";
}

std::string DescribeFolder(const std::filesystem::path& folder)
{
	const std::filesystem::path home = HomeFolder();
	if (home.empty())
		return base::ToUtf8(folder);
	const std::filesystem::path relative = folder.lexically_relative(home);
	if (relative.empty() || *relative.begin() == "..")
		return base::ToUtf8(folder);
	return relative == "." ? "~" : "~/" + base::ToUtf8(relative);
}

} // namespace platform
