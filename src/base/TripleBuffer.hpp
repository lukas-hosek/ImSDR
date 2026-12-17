// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/CacheLine.hpp"

#include <array>
#include <atomic>
#include <cstdint>

namespace base
{

// Hands the latest value from one thread to another. Neither side ever waits, and older values are skipped.
// The reader gets a reference, so reading a struct with strings or paths allocates nothing.
template <class T>
class TripleBuffer final
{
public:
	TripleBuffer() = default;

	explicit TripleBuffer(const T& initial)
	{
		for (Slot& slot : _slots)
			slot.value = initial;
	}

	// Writing thread only
	void Write(const T& value)
	{
		_slots[_writeIndex].value = value;
		_writeIndex = _middle.exchange(_writeIndex | kIsNew, std::memory_order_acq_rel) & kIndexMask;
	}

	// Reading thread only: true if there is a newer value
	bool Fetch()
	{
		if ((_middle.load(std::memory_order_relaxed) & kIsNew) == 0)
			return false;
		_readIndex = _middle.exchange(_readIndex, std::memory_order_acq_rel) & kIndexMask;
		return true;
	}

	// Reading thread only: valid until the next Fetch()
	const T& Get() const { return _slots[_readIndex].value; }

private:
	struct alignas(kCacheLineSize) Slot
	{
		T value = {};
	};

	static constexpr uint32_t kIndexMask = 3;
	static constexpr uint32_t kIsNew = 4;

	// Each thread owns one slot and the third is in the middle. Both sides only ever swap theirs with that one.
	std::array<Slot, 3> _slots;
	alignas(kCacheLineSize) uint32_t _writeIndex = 0;
	alignas(kCacheLineSize) std::atomic<uint32_t> _middle = 1;
	alignas(kCacheLineSize) uint32_t _readIndex = 2;
};

} // namespace base
