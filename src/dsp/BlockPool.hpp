// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Block.hpp"

#include <atomic>
#include <cassert>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace dsp
{

// The memory for the blocks of one run. Every user reserves as many blocks as it can hold at once, so nobody can use up
// the blocks that the others need. Must live until IsIdle() is true.
class BlockPool final
{
public:
	// Gives the blocks back when it is destroyed, on any thread
	class Reservation final
	{
	public:
		Reservation(BlockPool& pool, int blockCount) : _pool(&pool), _blockCount(blockCount) {}
		Reservation(Reservation&& other) noexcept
			: _pool(std::exchange(other._pool, nullptr)), _blockCount(other._blockCount) {}
		Reservation& operator=(Reservation&& other) = delete;

		~Reservation()
		{
			if (_pool != nullptr)
				_pool->_reservedCount.fetch_sub(_blockCount, std::memory_order_release);
		}

	private:
		BlockPool* _pool;
		int _blockCount;
	};

	explicit BlockPool(size_t bytesPerBlock) : _bytesPerBlock(bytesPerBlock) {}
	~BlockPool() { assert(IsIdle()); }

	// Main thread: allocates what isn't there already
	Reservation Reserve(int blockCount);

	// Producer's thread: never waits. Empty only if a user holds more blocks than it has reserved.
	base::Ref<Block> TryAcquire();

	// Main thread: all blocks are back and nobody has any reserved, so the pool may be destroyed
	bool IsIdle() const;

private:
	friend class Block;

	// Any thread: never waits
	void Return(const Block& block) noexcept;

	const size_t _bytesPerBlock;
	std::vector<std::unique_ptr<Block>> _blocks; // the pool owns them, not their references
	std::atomic<int> _reservedCount = 0;
	std::atomic<int> _freeCount = 0;
	// A stack. Any thread puts blocks on it, but only the producer takes them: with several takers, a block could be
	// taken and put back while another thread still looks at it.
	std::atomic<const Block*> _firstFree = nullptr;
};

} // namespace dsp
