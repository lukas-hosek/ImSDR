// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/CacheLine.hpp"

#include <atomic>
#include <memory>
#include <thread>
#include <utility>

namespace base
{

// A value that one thread replaces and another one reads, while neither sees a half-changed one. Unlike with a
// TripleBuffer, the reader never waits for anything and never frees the old value, whatever the value owns.
template <class T>
class Snapshot final
{
public:
	Snapshot() : Snapshot(std::make_unique<const T>()) {}
	explicit Snapshot(std::unique_ptr<const T> initial) : _owned(std::move(initial)), _current(_owned.get()) {}

	// Reading thread only. use(value) should be short, because Replace() waits for it.
	template <class Use>
	void Read(Use&& use)
	{
		const T* value = _current.load();
		// The value may have been replaced and freed before it was marked as used. Then the new one is taken.
		for (;;)
		{
			_inUse.store(value);
			const T* const latest = _current.load();
			if (latest == value)
				break;
			value = latest;
		}
		std::forward<Use>(use)(*value);
		_inUse.store(nullptr);
	}

	// Writing thread only
	const T& Get() const { return *_owned; }

	// Writing thread only. Once it returns, the reading thread no longer uses the old value.
	void Replace(std::unique_ptr<const T> next)
	{
		const std::unique_ptr<const T> previous = std::exchange(_owned, std::move(next));
		_current.store(_owned.get());
		while (_inUse.load() == previous.get())
			std::this_thread::yield();
	}

private:
	std::unique_ptr<const T> _owned;
	// Sequentially consistent, both of them: either the reader sees the new value, or the writer sees the mark
	alignas(kCacheLineSize) std::atomic<const T*> _current;
	alignas(kCacheLineSize) std::atomic<const T*> _inUse = nullptr;
};

} // namespace base
