// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/CacheLine.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

namespace base
{

// An array of numbers, aligned for SIMD. Its size changes only when the caller says so.
template <class T, size_t kLeastAlignment = kCacheLineSize>
class AlignedBuffer final
{
	static_assert(std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>);

public:
	AlignedBuffer() = default;
	explicit AlignedBuffer(size_t size) { Reset(size); }
	AlignedBuffer(AlignedBuffer&& other) noexcept
		: _data(std::move(other._data)), _size(std::exchange(other._size, 0)) {}

	AlignedBuffer& operator=(AlignedBuffer&& other) noexcept
	{
		_data = std::move(other._data);
		_size = std::exchange(other._size, 0);
		return *this;
	}

	// Everything is zero afterwards. Allocates if the size changes.
	void Reset(size_t size)
	{
		if (size != _size)
		{
			_data.reset(size == 0 ? nullptr : static_cast<T*>(::operator new(size * sizeof(T), kAlignment)));
			_size = size;
		}
		Clear();
	}

	void Clear() { std::uninitialized_value_construct_n(_data.get(), _size); }

	T* Data() { return _data.get(); }
	const T* Data() const { return _data.get(); }
	size_t Size() const { return _size; }
	std::span<T> Span() { return {_data.get(), _size}; }
	std::span<const T> Span() const { return {_data.get(), _size}; }
	T& operator[](size_t index) { return _data.get()[index]; }
	const T& operator[](size_t index) const { return _data.get()[index]; }

private:
	static constexpr std::align_val_t kAlignment{std::max(kLeastAlignment, alignof(T))};

	struct Deleter
	{
		void operator()(T* data) const { ::operator delete(data, kAlignment); }
	};

	std::unique_ptr<T, Deleter> _data;
	size_t _size = 0;
};

} // namespace base
