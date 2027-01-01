// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/Macros.hpp"

#include <algorithm>

namespace base
{

std::string ExpandMacros(std::string_view pattern, std::span<const Macro> macros)
{
	std::string text;
	while (!pattern.empty())
	{
		const size_t end = pattern.starts_with('{') ? pattern.find('}') : std::string_view::npos;
		const auto macro = end == std::string_view::npos ? macros.end()
			: std::ranges::find(macros, pattern.substr(1, end - 1), &Macro::name);
		if (macro == macros.end())
		{
			text += pattern[0];
			pattern.remove_prefix(1);
			continue;
		}
		text += macro->value;
		pattern.remove_prefix(end + 1);
	}
	return text;
}

} // namespace base
