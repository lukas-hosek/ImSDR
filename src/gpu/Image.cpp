// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Image.hpp"

#include "gpu/Check.hpp"

namespace gpu
{

constexpr VkFormat kImageFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkImageSubresourceRange kWholeImage{
	.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
	.levelCount = 1,
	.layerCount = 1,
};

Image::Image(const Device& device, VkExtent2D extent) : _device(device), _extent(extent)
{
	const VkImageCreateInfo imageInfo{
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.imageType = VK_IMAGE_TYPE_2D,
		.format = kImageFormat,
		.extent = {extent.width, extent.height, 1},
		.mipLevels = 1,
		.arrayLayers = 1,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_OPTIMAL,
		.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
	};
	Check(vkCreateImage(_device.Handle(), &imageInfo, nullptr, &_image), "Creating an image");
	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(_device.Handle(), _image, &requirements);
	const VkMemoryAllocateInfo memoryInfo{
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = requirements.size,
		.memoryTypeIndex =
			_device.SelectMemoryType(requirements.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
	};
	Check(vkAllocateMemory(_device.Handle(), &memoryInfo, nullptr, &_memory), "Allocating GPU memory");
	Check(vkBindImageMemory(_device.Handle(), _image, _memory, 0), "Binding an image");

	const VkImageViewCreateInfo viewInfo{
		.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
		.image = _image,
		.viewType = VK_IMAGE_VIEW_TYPE_2D,
		.format = kImageFormat,
		.subresourceRange = kWholeImage,
	};
	Check(vkCreateImageView(_device.Handle(), &viewInfo, nullptr, &_view), "Creating an image view");
}

Image::~Image()
{
	vkDestroyImageView(_device.Handle(), _view, nullptr);
	vkDestroyImage(_device.Handle(), _image, nullptr);
	vkFreeMemory(_device.Handle(), _memory, nullptr);
}

void Image::RecordCopy(VkCommandBuffer commands, const Buffer& pixels, VkExtent2D size, uint32_t firstRow) const
{
	const VkMemoryBarrier2 pixelsWritten{
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
		.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
		.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT,
		.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
		.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT,
	};
	VkImageMemoryBarrier2 image{
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
		// An earlier frame may still be drawn from it
		.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
		.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
		.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
		.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
		.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = _image,
		.subresourceRange = kWholeImage,
	};
	VkDependencyInfo dependency{
		.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
		.memoryBarrierCount = 1,
		.pMemoryBarriers = &pixelsWritten,
		.imageMemoryBarrierCount = 1,
		.pImageMemoryBarriers = &image,
	};
	vkCmdPipelineBarrier2(commands, &dependency);

	const uint32_t rowsUntilEnd = size.height - firstRow;
	const VkBufferImageCopy regions[] = {
		{
			.bufferOffset = VkDeviceSize{firstRow} * size.width * sizeof(uint32_t),
			.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
			.imageExtent = {size.width, rowsUntilEnd, 1},
		},
		{
			.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
			.imageOffset = {0, static_cast<int32_t>(rowsUntilEnd), 0},
			.imageExtent = {size.width, firstRow, 1},
		},
	};
	vkCmdCopyBufferToImage(commands, pixels.Handle(), _image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		firstRow > 0 ? 2 : 1, regions);

	const VkMemoryBarrier2 pixelsRead{
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
		.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
		.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
		.dstAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT,
	};
	image.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
	image.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
	image.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
	image.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
	image.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	image.newLayout = kLayout;
	dependency.pMemoryBarriers = &pixelsRead;
	vkCmdPipelineBarrier2(commands, &dependency);
}

} // namespace gpu
