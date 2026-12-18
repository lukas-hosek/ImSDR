// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "support/TemporaryFolder.hpp"

#include <filesystem>
#include <string>

namespace test
{

// Returns its metadata file: 0.1 s at 98 MHz, with a span of 1 MHz
inline std::filesystem::path WriteRecording(const TemporaryFolder& folder, const std::string& name)
{
	folder.Write(name + ".sigmf-data", std::string(400'000, 'x'));
	return folder.Write(name + ".sigmf-meta", R"({
		"global": {"core:datatype": "ci16_le", "core:sample_rate": 1e6},
		"captures": [{"core:sample_start": 0, "core:frequency": 98e6}]})");
}

} // namespace test
