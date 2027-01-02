// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IModule.hpp"
#include "modules/IRecordable.hpp"
#include "support/Test.hpp"

#include <filesystem>
#include <string>

namespace test
{

// "{date} {time} ...", with every macro that the module has
inline std::string PatternOfAllMacros(modules::IModule& module)
{
	std::string pattern;
	for (const modules::RecordingMacro& macro : module.AsRecordable()->RecordingMacros())
		pattern += (pattern.empty() ? "{" : " {") + macro.name + "}";
	return pattern;
}

// The folder has a recording that was made with that pattern for its folder and its name
inline void CheckAllMacrosAreFilledIn(const std::filesystem::path& folder)
{
	size_t fileCount = 0;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
	{
		const std::filesystem::path& path = entry.path();
		CHECK(!path.filename().string().contains('{'));
		if (!entry.is_regular_file())
			continue;
		++fileCount;
		CHECK_EQUAL(path.stem(), path.parent_path().filename());
		CHECK(path.parent_path().parent_path() == folder);
	}
	CHECK(fileCount > 0);
}

} // namespace test
