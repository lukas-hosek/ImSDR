// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>

namespace base
{

// Data of different threads is kept this far apart, otherwise their writes slow each other down.
// Not std::hardware_destructive_interference_size: GCC warns that it can differ between compiler versions.
constexpr size_t kCacheLineSize = 64;

} // namespace base
