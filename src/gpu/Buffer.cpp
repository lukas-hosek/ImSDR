// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Buffer.hpp"

#include "gpu/Check.hpp"

#include <stdexcept>

namespace gpu
{

struct MemoryWish
{
	VkMemoryPropertyFlags required;
	VkMemoryPropertyFlags preferred;
};

static MemoryWish WishFor(BufferUse use)
{
	constexpr VkMemoryPropertyFlags kMappable =
		VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	switch (use)
	{
	case BufferUse::Upload:
		// The GPU reads most data several times, so it should be on its side of the bus
		return {kMappable, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
	case BufferUse::ReadBack:
		// Without its cache the CPU reads very slowly
		return {kMappable, VK_MEMORY_PROPERTY_HOST_CACHED_BIT};
	case BufferUse::GpuOnly:
		break;
	}
	return {0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
}

Buffer::Buffer(const Device& device, BufferUse use, VkDeviceSize bytes) : _device(device), _bytes(bytes)
{
	const VkBufferCreateInfo bufferInfo{
		.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
		.size = bytes,
		.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
	};
	Check(vkCreateBuffer(_device.Handle(), &bufferInfo, nullptr, &_buffer), "Creating a buffer");
	VkMemoryRequirements requirements;
	vkGetBufferMemoryRequirements(_device.Handle(), _buffer, &requirements);

	const VkMemoryAllocateFlagsInfo flags{
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
		.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
	};
	const VkMemoryAllocateInfo memoryInfo{
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext = &flags,
		.allocationSize = requirements.size,
		.memoryTypeIndex = SelectMemoryType(use, requirements.memoryTypeBits),
	};
	Check(vkAllocateMemory(_device.Handle(), &memoryInfo, nullptr, &_memory), "Allocating GPU memory");
	Check(vkBindBufferMemory(_device.Handle(), _buffer, _memory, 0), "Binding a buffer");
	if (use != BufferUse::GpuOnly)
		Check(vkMapMemory(_device.Handle(), _memory, 0, VK_WHOLE_SIZE, 0, &_mapped), "Mapping a buffer");

	const VkBufferDeviceAddressInfo address{
		.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
		.buffer = _buffer,
	};
	_address = vkGetBufferDeviceAddress(_device.Handle(), &address);
}

Buffer::~Buffer()
{
	vkDestroyBuffer(_device.Handle(), _buffer, nullptr);
	vkFreeMemory(_device.Handle(), _memory, nullptr);
}

uint32_t Buffer::SelectMemoryType(BufferUse use, uint32_t allowedTypes) const
{
	VkPhysicalDeviceMemoryProperties properties;
	vkGetPhysicalDeviceMemoryProperties(_device.PhysicalDevice(), &properties);
	const MemoryWish wish = WishFor(use);
	for (const VkMemoryPropertyFlags flags : {wish.required | wish.preferred, wish.required})
	{
		for (uint32_t index = 0; index < properties.memoryTypeCount; ++index)
		{
			const bool isAllowed = (allowedTypes & (1u << index)) != 0;
			if (isAllowed && (properties.memoryTypes[index].propertyFlags & flags) == flags)
				return index;
		}
	}
	throw std::runtime_error("The GPU has no suitable memory");
}

} // namespace gpu
