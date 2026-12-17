// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <string_view>

namespace test
{

// A new empty folder, deleted with everything in it at the end
class TemporaryFolder final
{
public:
	TemporaryFolder()
		: _path(std::filesystem::temp_directory_path() / std::format("imsdr-test-{:08x}", std::random_device()()))
	{
		std::filesystem::create_directory(_path);
	}

	~TemporaryFolder()
	{
		std::error_code ignored;
		std::filesystem::remove_all(_path, ignored);
	}

	TemporaryFolder(const TemporaryFolder&) = delete;
	TemporaryFolder& operator=(const TemporaryFolder&) = delete;

	const std::filesystem::path& Path() const { return _path; }

	std::filesystem::path Write(const std::filesystem::path& name, std::string_view content) const
	{
		std::ofstream(_path / name, std::ios::binary) << content;
		return _path / name;
	}

private:
	std::filesystem::path _path;
};

} // namespace test
