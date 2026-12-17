// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Device.hpp"

#include <cstddef>
#include <span>

namespace gpu
{

enum class BufferUse
{
	GpuOnly,
	Upload,  // written by the CPU, read by the GPU
	ReadBack // written by the GPU, read by the CPU
};

// Memory that shaders reach through its address, without any descriptors
class Buffer final
{
public:
	Buffer(const Device& device, BufferUse use, VkDeviceSize bytes);
	~Buffer();
	Buffer(const Buffer&) = delete;
	Buffer& operator=(const Buffer&) = delete;

	[[nodiscard]] VkDeviceAddress Address() const noexcept { return _address; }

	// The buffer as the CPU sees it, for every use but GpuOnly. Needs no flushing.
	template <class Item>
	[[nodiscard]] std::span<Item> Items() const
	{
		return {static_cast<Item*>(_mapped), static_cast<size_t>(_bytes) / sizeof(Item)};
	}

private:
	[[nodiscard]] uint32_t SelectMemoryType(BufferUse use, uint32_t allowedTypes) const;

	const Device& _device;
	const VkDeviceSize _bytes;
	VkBuffer _buffer = VK_NULL_HANDLE;
	VkDeviceMemory _memory = VK_NULL_HANDLE;
	VkDeviceAddress _address = 0;
	void* _mapped = nullptr;
};

} // namespace gpu
