// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace io
{

// Of the disk that a folder is on, as far as this user may fill it
struct DiskSpace
{
	uint64_t freeBytes = 0;
	uint64_t totalBytes = 0;
};

// The folder itself, or the nearest one above it that exists. A folder for recordings is only made by the first one.
std::filesystem::path ExistingFolderAbove(std::filesystem::path folder);

// Also of a folder that doesn't exist yet. Empty if the system can't tell. May wait for a network drive.
std::optional<DiskSpace> GetDiskSpace(const std::filesystem::path& folder);

// For the user: why writing to a file in this folder has just failed
std::string DescribeWriteFailure(const std::filesystem::path& folder);

} // namespace io
