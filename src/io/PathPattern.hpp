// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Macros.hpp"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace io
{

// Fills in a pattern such as "{date} {freq}", which gives "2026-12-13 96.6 MHz". Characters that a file name can't have
// on some system become "_", and nothing at all becomes "Recording".
std::string ExpandFileName(std::string_view pattern, std::span<const base::Macro> macros);

// The same for each part of a path: "/iq/{year}-{month}" gives "/iq/2026-12". A value never makes a folder of its own or
// leads out of one. A part without a macro stays as it is, so that every folder that exists can be used.
std::filesystem::path ExpandFolder(const std::filesystem::path& pattern, std::span<const base::Macro> macros);

} // namespace io
