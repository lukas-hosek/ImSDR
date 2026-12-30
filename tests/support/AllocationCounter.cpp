// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/AllocationCounter.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <new>

namespace test
{

static thread_local uint64_t allocationCount = 0;
static std::atomic<uint64_t> totalAllocationCount = 0;

uint64_t AllocationCount() { return allocationCount; }
uint64_t TotalAllocationCount() { return totalAllocationCount; }

static void* TryAllocate(size_t size, size_t alignment) noexcept
{
	++allocationCount;
	++totalAllocationCount;
	// The size has to be a multiple of the alignment, and new never returns null for 0
	return std::aligned_alloc(alignment, std::max<size_t>(1, (size + alignment - 1) / alignment) * alignment);
}

static void* Allocate(size_t size, size_t alignment)
{
	void* const memory = TryAllocate(size, alignment);
	if (memory == nullptr)
		throw std::bad_alloc();
	return memory;
}

} // namespace test

// Every form, also those that would call these by default: the sanitizers replace each of them with their own
void* operator new(size_t size) { return test::Allocate(size, __STDCPP_DEFAULT_NEW_ALIGNMENT__); }
void* operator new[](size_t size) { return test::Allocate(size, __STDCPP_DEFAULT_NEW_ALIGNMENT__); }
void* operator new(size_t size, std::align_val_t alignment)
{
	return test::Allocate(size, static_cast<size_t>(alignment));
}
void* operator new[](size_t size, std::align_val_t alignment)
{
	return test::Allocate(size, static_cast<size_t>(alignment));
}
void* operator new(size_t size, const std::nothrow_t&) noexcept
{
	return test::TryAllocate(size, __STDCPP_DEFAULT_NEW_ALIGNMENT__);
}
void* operator new[](size_t size, const std::nothrow_t&) noexcept
{
	return test::TryAllocate(size, __STDCPP_DEFAULT_NEW_ALIGNMENT__);
}
void* operator new(size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
	return test::TryAllocate(size, static_cast<size_t>(alignment));
}
void* operator new[](size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
	return test::TryAllocate(size, static_cast<size_t>(alignment));
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, size_t) noexcept { std::free(memory); }
void operator delete(void* memory, std::align_val_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::align_val_t) noexcept { std::free(memory); }
void operator delete(void* memory, size_t, std::align_val_t) noexcept { std::free(memory); }
void operator delete[](void* memory, size_t, std::align_val_t) noexcept { std::free(memory); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete[](void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete(void* memory, std::align_val_t, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete[](void* memory, std::align_val_t, const std::nothrow_t&) noexcept { std::free(memory); }
