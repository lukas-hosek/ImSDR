// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/TextFile.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <iterator>

static int CountFiles(const std::filesystem::path& folder)
{
	using Iterator = std::filesystem::directory_iterator;
	return static_cast<int>(std::distance(Iterator(folder), Iterator()));
}

TEST(TextFileIsReplaced)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Path() / "ü.json";
	CHECK(io::ReplaceTextFile(path, "a longer first one").has_value());
	// With what a text may contain, and longer than one part of reading it
	const std::string text = std::string("\0\r\n\xFF", 4) + std::string(40'000, 'x');
	CHECK(io::ReplaceTextFile(path, text).has_value());
	CHECK(io::ReadTextFile(path, "It") == text);
	CHECK_EQUAL(CountFiles(folder.Path()), 1);
}

TEST(TextFileThatCanNotBeReplacedStays)
{
	const test::TemporaryFolder folder;
	// A folder can't be replaced by a file
	const std::filesystem::path path = folder.Path() / "folder";
	std::filesystem::create_directory(path);
	const std::expected<void, std::string> result = io::ReplaceTextFile(path, "text");
	CHECK(!result.has_value());
	CHECK_EQUAL(result.error(), "Can't write the file");
	CHECK_EQUAL(CountFiles(folder.Path()), 1);
	CHECK(!io::ReplaceTextFile(folder.Path() / "missing" / "file", "text").has_value());
}

TEST(OwnFileMakesItsFolder)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Path() / "config" / "imsdr" / "file.json";
	CHECK(io::ReplaceOwnFile(path, "text").has_value());
	CHECK(io::ReadTextFile(path, "It") == "text");
}

TEST(BrokenTextFileIsKept)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Write("file.json", "damaged");
	const std::filesystem::path copy = io::KeepBrokenCopy(path);
	CHECK(copy == folder.Path() / "file.json.broken");
	CHECK(io::ReplaceTextFile(path, "damaged too").has_value());
	CHECK(io::ReadTextFile(copy, "It") == "damaged");
	// In place of the last one
	CHECK(io::KeepBrokenCopy(path) == copy);
	CHECK(io::ReadTextFile(copy, "It") == "damaged too");
	CHECK(io::KeepBrokenCopy(folder.Path() / "missing").empty());
}

TEST(TextFileMayBeSomethingElse)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Write("large", "");
	std::filesystem::resize_file(path, (uint64_t{32} << 20) + 1);
	CHECK_EQUAL(io::ReadTextFile(path, "The file").error(), "The file is too large");
	CHECK_EQUAL(io::ReadTextFile(folder.Path() / "missing", "The file").error(), "The file can't be opened");
	CHECK_EQUAL(io::ReadTextFile(folder.Path(), "The file").error(), "The file can't be read");
}
