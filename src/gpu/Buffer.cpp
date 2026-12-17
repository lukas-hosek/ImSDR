// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Buffer.hpp"

#include "gpu/Check.hpp"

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
		.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
			VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
	};
	Check(vkCreateBuffer(_device.Handle(), &bufferInfo, nullptr, &_buffer), "Creating a buffer");
	VkMemoryRequirements requirements;
	vkGetBufferMemoryRequirements(_device.Handle(), _buffer, &requirements);

	const MemoryWish wish = WishFor(use);
	const VkMemoryAllocateFlagsInfo flags{
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
		.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
	};
	const VkMemoryAllocateInfo memoryInfo{
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext = &flags,
		.allocationSize = requirements.size,
		.memoryTypeIndex = _device.SelectMemoryType(requirements.memoryTypeBits, wish.required, wish.preferred),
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

} // namespace gpu
