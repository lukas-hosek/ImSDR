// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <span>
#include <string>
#include <string_view>

namespace base
{

struct Macro
{
	std::string name; // "freq", which stands as "{freq}" in a pattern
	std::string value;
};

// A macro that isn't among them stays as it is written. A value isn't searched for macros.
std::string ExpandMacros(std::string_view pattern, std::span<const Macro> macros);

} // namespace base
