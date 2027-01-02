// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Folders.hpp"

#include "base/Paths.hpp"

#include <SDL3/SDL_filesystem.h>
#include <cstdlib>

namespace platform
{

std::filesystem::path HomeFolder()
{
	const char* const home = SDL_GetUserFolder(SDL_FOLDER_HOME);
	// SDL ends it with a slash
	return home == nullptr ? std::filesystem::path() : base::PathFromUtf8(home).parent_path();
}

// Of what belongs to the user
static std::filesystem::path BaseFolder()
{
	const std::filesystem::path home = HomeFolder();
	return home.empty() ? std::filesystem::current_path() : home;
}

std::filesystem::path ConfigFolder()
{
	// By the XDG specification, a relative path doesn't count
	const char* const configured = std::getenv("XDG_CONFIG_HOME");
	const std::filesystem::path folder = configured != nullptr ? configured : "";
	return (folder.is_absolute() ? folder : BaseFolder() / ".config") / "imsdr";
}

std::filesystem::path DefaultRecordingFolder() { return BaseFolder() / "ImSDR" / "Recordings"; }

std::filesystem::path DefaultBasebandFolder() { return BaseFolder() / "ImSDR" / "Baseband"; }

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

std::filesystem::path ParseFolder(std::string_view text)
{
	std::filesystem::path typed = base::PathFromUtf8(text);
	// Without a slash at the end, so that it equals the same folder from elsewhere
	if (!typed.has_filename() && typed.has_relative_path())
		typed = typed.parent_path();
	if (typed.empty() || typed.is_absolute())
		return typed;
	std::filesystem::path folder = BaseFolder();
	auto part = typed.begin();
	if (*part == "~")
		++part;
	for (; part != typed.end(); ++part)
		folder /= *part;
	return folder;
}

} // namespace platform
