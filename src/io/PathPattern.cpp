// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/PathPattern.hpp"

#include "base/Paths.hpp"

namespace io
{

// Windows forbids the most, and Linux only "/"
static bool IsForbiddenInFileName(char character)
{
	return static_cast<unsigned char>(character) < 0x20 || std::string_view(R"(<>:"/\|?*)").contains(character);
}

std::string ExpandFileName(std::string_view pattern, std::span<const base::Macro> macros)
{
	std::string name = base::ExpandMacros(pattern, macros);
	for (char& character : name)
		if (IsForbiddenInFileName(character))
			character = '_';
	// Windows drops them from the end of a name
	name.erase(name.find_last_not_of(". ") + 1);
	if (name.empty())
		return "Recording";
	return name;
}

std::filesystem::path ExpandFolder(const std::filesystem::path& pattern, std::span<const base::Macro> macros)
{
	std::filesystem::path folder;
	for (const std::filesystem::path& part : pattern)
	{
		const std::string text = base::ToUtf8(part);
		const bool hasMacro = base::ExpandMacros(text, macros) != text;
		folder /= hasMacro ? base::PathFromUtf8(ExpandFileName(text, macros)) : part;
	}
	return folder;
}

} // namespace io
