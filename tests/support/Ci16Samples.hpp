// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace test
{

// The bytes of ci16 samples in which sample k has I = k and Q = -k, so that every one can be told apart
inline std::vector<std::byte> MakeCi16Samples(int first, int count)
{
	std::vector<int16_t> values;
	for (int k = first; k < first + count; ++k)
	{
		values.push_back(int16_t(k));
		values.push_back(int16_t(-k));
	}
	const auto* bytes = reinterpret_cast<const std::byte*>(values.data());
	return std::vector<std::byte>(bytes, bytes + values.size() * sizeof(int16_t));
}

} // namespace test
