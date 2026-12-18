// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/DiskSpace.hpp"

#include <system_error>

namespace io
{

std::filesystem::path ExistingFolderAbove(std::filesystem::path folder)
{
	std::error_code error;
	while (folder.has_relative_path() && !std::filesystem::is_directory(folder, error))
		folder = folder.parent_path();
	return folder;
}

std::optional<DiskSpace> GetDiskSpace(const std::filesystem::path& folder)
{
	std::error_code error;
	const std::filesystem::space_info space = std::filesystem::space(ExistingFolderAbove(folder), error);
	if (error || space.capacity == 0 || space.capacity == static_cast<std::uintmax_t>(-1))
		return std::nullopt;
	return DiskSpace{.freeBytes = space.available, .totalBytes = space.capacity};
}

} // namespace io
