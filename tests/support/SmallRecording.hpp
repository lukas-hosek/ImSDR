// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "support/TemporaryFolder.hpp"

#include <filesystem>
#include <format>
#include <string>

namespace test
{

// Returns its metadata file: 100,000 samples at 98 MHz, with a span of 1 MHz unless another one is given
inline std::filesystem::path WriteRecording(const TemporaryFolder& folder, const std::string& name,
	double sampleRate = 1e6)
{
	folder.Write(name + ".sigmf-data", std::string(400'000, 'x'));
	return folder.Write(name + ".sigmf-meta", std::format(R"({{
		"global": {{"core:datatype": "ci16_le", "core:sample_rate": {}}},
		"captures": [{{"core:sample_start": 0, "core:frequency": 98e6}}]}})", sampleRate));
}

} // namespace test
