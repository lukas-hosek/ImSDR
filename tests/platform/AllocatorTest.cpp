// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/AlignedBuffer.hpp"
#include "platform/Allocator.hpp"
#include "support/Test.hpp"

#include <cstddef>
#include <memory>
#include <vector>

#include <malloc.h>

static size_t HeapBytes()
{
	return mallinfo2().arena;
}

// Blocks with a small object behind each, as after several starts and stops
static size_t HeapGrowthAfterBlocksAreFreed()
{
	constexpr size_t kBlockBytes = size_t{1} << 20;
	constexpr int kBlockCount = 50;
	// Freeing a large piece is what raises glibc's limit
	base::AlignedBuffer<std::byte>(4 * kBlockBytes);

	const size_t before = HeapBytes();
	std::vector<std::unique_ptr<int>> smallObjects;
	{
		std::vector<base::AlignedBuffer<std::byte>> blocks;
		for (int i = 0; i < kBlockCount; ++i)
		{
			blocks.emplace_back(kBlockBytes);
			smallObjects.push_back(std::make_unique<int>(i));
		}
	}
	return HeapBytes() - before;
}

TEST(FreedBlocksGoBackToTheSystem)
{
	if (test::kHasSanitizer) // has an allocator of its own
		return;
	// Without the setting they stay, or this test would show nothing
	CHECK(HeapGrowthAfterBlocksAreFreed() > 40'000'000);
	malloc_trim(0);
	platform::SetUpAllocator();
	CHECK(HeapGrowthAfterBlocksAreFreed() < 1'000'000);
}
