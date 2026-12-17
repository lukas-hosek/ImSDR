// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace base
{

// Base class for objects with several owners. The count is part of the object, so a reference costs no allocation.
class RefCounted
{
public:
	RefCounted(const RefCounted&) = delete;
	RefCounted& operator=(const RefCounted&) = delete;

	void AddReference() const noexcept { _referenceCount.fetch_add(1, std::memory_order_relaxed); }

	void RemoveReference() const noexcept
	{
		// The thread that removes the last reference has to see everything the other owners did to the object
		if (_referenceCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
			OnUnreferenced();
	}

protected:
	RefCounted() = default;
	virtual ~RefCounted() = default;

private:
	// On the thread that had the last reference. Objects released by a processing thread go back to a pool here instead.
	virtual void OnUnreferenced() const noexcept { delete this; }

	mutable std::atomic<uint32_t> _referenceCount = 0;
};

// Holds a reference to a RefCounted object, or to nothing
template <class T>
class Ref final
{
public:
	Ref() = default;
	Ref(std::nullptr_t) {}

	explicit Ref(T* object) : _object(object)
	{
		if (_object != nullptr)
			_object->AddReference();
	}

	Ref(const Ref& other) : Ref(other._object) {}
	Ref(Ref&& other) noexcept : _object(std::exchange(other._object, nullptr)) {}

	// To a base class, or from T to const T
	template <class Other>
		requires std::convertible_to<Other*, T*>
	Ref(const Ref<Other>& other) : Ref(other.Get())
	{
	}

	~Ref()
	{
		if (_object != nullptr)
			_object->RemoveReference();
	}

	Ref& operator=(Ref other) noexcept
	{
		std::swap(_object, other._object);
		return *this;
	}

	T* Get() const { return _object; }
	T* operator->() const { return _object; }
	T& operator*() const { return *_object; }
	explicit operator bool() const { return _object != nullptr; }
	bool operator==(const Ref& other) const = default;

private:
	T* _object = nullptr;
};

template <class T, class... Arguments>
Ref<T> MakeRef(Arguments&&... arguments)
{
	return Ref<T>(new T(std::forward<Arguments>(arguments)...));
}

} // namespace base
