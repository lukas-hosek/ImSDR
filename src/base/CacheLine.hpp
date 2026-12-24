// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>

namespace base
{

// Data of different threads is kept this far apart, otherwise their writes slow each other down.
// Not std::hardware_destructive_interference_size: GCC warns that it can differ between compiler versions.
constexpr size_t kCacheLineSize = 64;

// Of the smallest memory pages. A vector that reaches from one into the next takes some CPUs 36 cycles to load, so a
// loop that slides over few samples again and again is faster if they are all in one page.
constexpr size_t kPageSize = 4096;

} // namespace base
