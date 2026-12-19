// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Allocator.hpp"

#include <malloc.h>

namespace platform
{

// glibc's own value at the start
constexpr int kOwnMappingBytes = 128 << 10;

void SetUpAllocator()
{
	// glibc gives a large piece a mapping of its own, but raises the limit for that up to 32 MB as such pieces are
	// freed. From then on the blocks come from the heap, where a small object behind them keeps the system from getting
	// them back: after some hours of starting and stopping, that was most of 500 MB. A limit that is set stays as it is.
	mallopt(M_MMAP_THRESHOLD, kOwnMappingBytes);
}

} // namespace platform
