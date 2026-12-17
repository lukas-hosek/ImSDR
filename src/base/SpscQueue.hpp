// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/CacheLine.hpp"

#include <atomic>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace base
{

// A queue from one thread to one other thread. Neither side ever waits or allocates.
template <class T>
class SpscQueue final
{
public:
	explicit SpscQueue(size_t capacity) : _items(capacity) {}

	// Pushing thread only: false if the queue is full, and the item then stays with the caller
	bool TryPush(T&& item)
	{
		const size_t pushCount = _pushCount.load(std::memory_order_relaxed);
		if (pushCount - _popCount.load(std::memory_order_acquire) == _items.size())
			return false;
		_items[pushCount % _items.size()] = std::move(item);
		_pushCount.store(pushCount + 1, std::memory_order_release);
		return true;
	}

	// Popping thread only
	std::optional<T> TryPop()
	{
		const size_t popCount = _popCount.load(std::memory_order_relaxed);
		if (popCount == _pushCount.load(std::memory_order_acquire))
			return std::nullopt;
		// The slot must not keep what the item owns, such as a reference to a block
		std::optional<T> item = std::exchange(_items[popCount % _items.size()], T());
		_popCount.store(popCount + 1, std::memory_order_release);
		return item;
	}

	// Any thread: what it was a moment ago
	size_t Size() const
	{
		// In this order the result can't be negative
		const size_t popCount = _popCount.load(std::memory_order_acquire);
		const size_t size = _pushCount.load(std::memory_order_acquire) - popCount;
		return size < _items.size() ? size : _items.size();
	}

	size_t Capacity() const { return _items.size(); }

private:
	std::vector<T> _items;
	alignas(kCacheLineSize) std::atomic<size_t> _pushCount = 0;
	alignas(kCacheLineSize) std::atomic<size_t> _popCount = 0;
};

} // namespace base
