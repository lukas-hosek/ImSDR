// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockPool.hpp"
#include "support/Test.hpp"

#include <vector>

TEST(PoolHasAsManyBlocksAsReserved)
{
	dsp::BlockPool pool(64);
	CHECK(!pool.TryAcquire());
	{
		const dsp::BlockPool::Reservation first = pool.Reserve(2);
		const dsp::BlockPool::Reservation second = pool.Reserve(1);
		std::vector<dsp::BlockRef> blocks;
		while (const base::Ref<dsp::Block> block = pool.TryAcquire())
			blocks.push_back(block);
		CHECK_EQUAL(blocks.size(), 3u);
		CHECK(!pool.IsIdle());

		const dsp::Block* const returned = blocks.back().Get();
		blocks.pop_back();
		CHECK(pool.TryAcquire().Get() == returned);
	}
	CHECK(pool.IsIdle());
}

TEST(PoolReusesBlocksOfFormerUsers)
{
	dsp::BlockPool pool(64);
	for (int i = 0; i < 10; ++i)
		const dsp::BlockPool::Reservation reservation = pool.Reserve(3);
	std::vector<dsp::BlockRef> blocks;
	while (const base::Ref<dsp::Block> block = pool.TryAcquire())
		blocks.push_back(block);
	CHECK_EQUAL(blocks.size(), 3u);
	CHECK(!pool.IsIdle());
}

TEST(BlocksKnowTheirSizeInEachFormat)
{
	dsp::BlockPool pool(64);
	const dsp::BlockPool::Reservation reservation = pool.Reserve(1);
	const base::Ref<dsp::Block> block = pool.TryAcquire();
	block->Prepare({.firstSample = 5}, dsp::SampleFormat::Ci8, 10);
	CHECK_EQUAL(block->Bytes().size(), 20u);
	CHECK_EQUAL(block->Info().firstSample, 5u);
	block->Prepare({}, dsp::SampleFormat::Ci16, 10);
	CHECK_EQUAL(block->WritableBytes().size(), 40u);
	block->Prepare({}, dsp::SampleFormat::Cf32, 8);
	CHECK_EQUAL(block->Bytes().size(), 64u);
	CHECK_EQUAL(block->Samples().size(), 8u);
}
