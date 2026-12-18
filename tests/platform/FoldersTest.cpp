// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Folders.hpp"
#include "support/Test.hpp"

TEST(RecordingsGoIntoTheHomeFolder)
{
	const std::filesystem::path home = platform::HomeFolder();
	CHECK(!home.empty());
	CHECK(home.is_absolute());
	CHECK(platform::DefaultRecordingFolder() == home / "ImSDR" / "Recordings");
}

TEST(FoldersInTheHomeFolderBeginWithATilde)
{
	const std::filesystem::path home = platform::HomeFolder();
	CHECK_EQUAL(platform::DescribeFolder(platform::DefaultRecordingFolder()), "~/ImSDR/Recordings");
	CHECK_EQUAL(platform::DescribeFolder(home), "~");
	CHECK_EQUAL(platform::DescribeFolder(home / "Radio ü"), "~/Radio ü");
	// Elsewhere, and beside the home folder
	CHECK_EQUAL(platform::DescribeFolder("/mnt/disk/Recordings"), "/mnt/disk/Recordings");
	const std::filesystem::path beside = home.parent_path() / (home.filename().string() + "2");
	CHECK_EQUAL(platform::DescribeFolder(beside), beside.generic_string());
}
