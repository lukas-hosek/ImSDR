// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstdint>

namespace test
{

// How often this thread has allocated memory. Needs AllocationCounter.cpp in the test program, which replaces the
// operators new and delete.
uint64_t AllocationCount();
// All threads together
uint64_t TotalAllocationCount();

} // namespace test
