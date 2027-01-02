// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Folders.hpp"
#include "support/Test.hpp"

#include <cstdlib>

TEST(RecordingsGoIntoTheHomeFolder)
{
	const std::filesystem::path home = platform::HomeFolder();
	CHECK(!home.empty());
	CHECK(home.is_absolute());
	CHECK(platform::DefaultRecordingFolder() == home / "ImSDR" / "Recordings");
	CHECK(platform::DefaultBasebandFolder() == home / "ImSDR" / "Baseband");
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

TEST(TypedFoldersAreInTheHomeFolderUnlessTheySayAnother)
{
	const std::filesystem::path home = platform::HomeFolder();
	CHECK(platform::ParseFolder("/mnt/iq/{date}") == "/mnt/iq/{date}");
	CHECK(platform::ParseFolder("~") == home);
	CHECK(platform::ParseFolder("~/Radio ü/{year}-{month}") == home / "Radio ü" / "{year}-{month}");
	CHECK(platform::ParseFolder("iq/{year}") == home / "iq" / "{year}");
	// Not the home folder of another user, as in a shell
	CHECK(platform::ParseFolder("~someone/iq") == home / "~someone" / "iq");
	CHECK(platform::ParseFolder("").empty());
	CHECK(platform::ParseFolder("~/ImSDR/Recordings/") == platform::DefaultRecordingFolder());
	CHECK(platform::ParseFolder("/mnt/iq/") == "/mnt/iq");
	CHECK(platform::ParseFolder("~/") == home);
	for (const char* const text : {"~", "~/iq/{year}", "/mnt/iq", "/", "~/~someone"})
		CHECK_EQUAL(platform::DescribeFolder(platform::ParseFolder(text)), text);
}

TEST(SettingsGoWhereTheSystemWantsThem)
{
	const char* const configured = std::getenv("XDG_CONFIG_HOME");
	const std::string before = configured != nullptr ? configured : "";
	setenv("XDG_CONFIG_HOME", "/somewhere/else", 1);
	CHECK_EQUAL(platform::ConfigFolder().generic_string(), "/somewhere/else/imsdr");
	const std::filesystem::path usual = platform::HomeFolder() / ".config" / "imsdr";
	for (const char* const ignored : {"", "relative"})
	{
		setenv("XDG_CONFIG_HOME", ignored, 1);
		CHECK(platform::ConfigFolder() == usual);
	}
	unsetenv("XDG_CONFIG_HOME");
	CHECK(platform::ConfigFolder() == usual);
	if (configured != nullptr)
		setenv("XDG_CONFIG_HOME", before.c_str(), 1);
}
