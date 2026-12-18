// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/TextFile.hpp"

#include "io/DiskSpace.hpp"

#include <array>
#include <format>
#include <fstream>
#include <system_error>
#include <utility>

namespace io
{

// Room for the metadata of a recording with 100,000 annotations
constexpr size_t kMaxTextFileBytes = size_t{32} << 20;

std::expected<std::string, std::string> ReadTextFile(const std::filesystem::path& path, std::string_view name)
{
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return std::unexpected(std::format("{} can't be opened", name));
	// With read(), because the iterators of a stream throw if the disk fails
	std::string text;
	std::array<char, 16384> part;
	while (file.read(part.data(), part.size()) || file.gcount() > 0)
	{
		text.append(part.data(), static_cast<size_t>(file.gcount()));
		if (text.size() > kMaxTextFileBytes)
			return std::unexpected(std::format("{} is too large", name));
	}
	if (file.bad())
		return std::unexpected(std::format("{} can't be read", name));
	return text;
}

std::expected<void, std::string> ReplaceTextFile(const std::filesystem::path& path, std::string_view text)
{
	std::filesystem::path partPath = path;
	partPath += ".part";
	std::ofstream file(partPath, std::ios::binary | std::ios::trunc);
	file << text;
	file.close();
	std::error_code error;
	if (file)
		std::filesystem::rename(partPath, path, error);
	if (!file || error)
	{
		std::string failure = DescribeWriteFailure(path.parent_path());
		std::filesystem::remove(partPath, error);
		return std::unexpected(std::move(failure));
	}
	return {};
}

std::expected<void, std::string> ReplaceOwnFile(const std::filesystem::path& path, std::string_view text)
{
	std::error_code ignored; // Writing fails then, and tells why
	std::filesystem::create_directories(path.parent_path(), ignored);
	return ReplaceTextFile(path, text);
}

std::filesystem::path KeepBrokenCopy(const std::filesystem::path& path)
{
	std::filesystem::path copy = path;
	copy += ".broken";
	std::error_code error;
	std::filesystem::copy_file(path, copy, std::filesystem::copy_options::overwrite_existing, error);
	return error ? std::filesystem::path() : copy;
}

} // namespace io
