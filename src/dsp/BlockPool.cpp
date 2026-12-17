// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockPool.hpp"

namespace dsp
{

BlockPool::Reservation BlockPool::Reserve(int blockCount)
{
	const int reservedCount = _reservedCount.fetch_add(blockCount, std::memory_order_acquire) + blockCount;
	// Created first: it takes the count back if there is no memory for the blocks
	Reservation reservation(*this, blockCount);
	while (static_cast<int>(_blocks.size()) < reservedCount)
	{
		_blocks.push_back(std::make_unique<Block>(*this, _bytesPerBlock));
		Return(*_blocks.back());
	}
	return reservation;
}

base::Ref<Block> BlockPool::TryAcquire()
{
	const Block* block = _firstFree.load(std::memory_order_acquire);
	while (block != nullptr && !_firstFree.compare_exchange_weak(block, block->_nextFree, std::memory_order_acquire))
	{
	}
	if (block == nullptr)
		return nullptr;
	_freeCount.fetch_sub(1, std::memory_order_relaxed);
	return base::Ref<Block>(const_cast<Block*>(block));
}

void BlockPool::Return(const Block& block) noexcept
{
	block._nextFree = _firstFree.load(std::memory_order_relaxed);
	while (!_firstFree.compare_exchange_weak(block._nextFree, &block, std::memory_order_release,
		std::memory_order_relaxed))
	{
	}
	// Last: once all blocks are counted, the main thread may destroy the pool
	_freeCount.fetch_add(1, std::memory_order_release);
}

bool BlockPool::IsIdle() const
{
	return _reservedCount.load(std::memory_order_acquire) == 0
		&& _freeCount.load(std::memory_order_acquire) == static_cast<int>(_blocks.size());
}

} // namespace dsp
