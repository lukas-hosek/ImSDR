// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/DiskSpace.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

// A folder for recordings is only made by the first of them
TEST(DiskSpaceIsThatOfTheNextFolderAbove)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path missing = folder.Path() / "a" / "b";
	CHECK(io::ExistingFolderAbove(missing) == folder.Path());
	CHECK(io::ExistingFolderAbove(folder.Path()) == folder.Path());
	const std::optional<io::DiskSpace> space = io::GetDiskSpace(missing);
	CHECK(space.has_value());
	CHECK(space->freeBytes > 0);
	CHECK(space->totalBytes >= space->freeBytes);
	CHECK_EQUAL(space->totalBytes, io::GetDiskSpace(folder.Path())->totalBytes);
}
