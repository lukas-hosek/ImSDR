// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/CommandRing.hpp"
#include "gpu/Image.hpp"

#include <vector>

namespace tests
{

// The top left corner of an image as fragment shaders would see it, row after row. Waits for the GPU.
inline std::vector<uint32_t> ReadImage(const gpu::Device& device, const gpu::Image& image, VkExtent2D size)
{
	const gpu::Buffer pixels(
		device, gpu::BufferUse::ReadBack, VkDeviceSize{size.width} * size.height * sizeof(uint32_t));
	gpu::CommandRing ring(device, 1);
	const VkCommandBuffer commands = ring.Begin();
	const VkImageMemoryBarrier2 barrier{
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
		.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
		.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
		.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT,
		.oldLayout = gpu::Image::kLayout,
		.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = image.Handle(),
		.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
	};
	const VkDependencyInfo dependency{
		.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
		.imageMemoryBarrierCount = 1,
		.pImageMemoryBarriers = &barrier,
	};
	vkCmdPipelineBarrier2(commands, &dependency);
	const VkBufferImageCopy region{
		.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
		.imageExtent = {size.width, size.height, 1},
	};
	vkCmdCopyImageToBuffer(
		commands, image.Handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pixels.Handle(), 1, &region);
	const VkMemoryBarrier2 readBack{
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
		.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
		.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
		.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
		.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT,
	};
	// The image can be read or drawn again afterwards
	VkImageMemoryBarrier2 restored = barrier;
	restored.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
	restored.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
	restored.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
	restored.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	restored.newLayout = gpu::Image::kLayout;
	const VkDependencyInfo readBackDependency{
		.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
		.memoryBarrierCount = 1,
		.pMemoryBarriers = &readBack,
		.imageMemoryBarrierCount = 1,
		.pImageMemoryBarriers = &restored,
	};
	vkCmdPipelineBarrier2(commands, &readBackDependency);
	ring.Submit();
	ring.WaitForAll();
	const std::span<const uint32_t> result = pixels.Items<uint32_t>();
	return {result.begin(), result.end()};
}

} // namespace tests
