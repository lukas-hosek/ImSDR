// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Swapchain.hpp"

#include "gpu/Check.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace gpu
{

VkSemaphore CreateSemaphore(VkDevice device)
{
	const VkSemaphoreCreateInfo info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
	VkSemaphore semaphore = VK_NULL_HANDLE;
	Check(vkCreateSemaphore(device, &info, nullptr, &semaphore), "Creating a semaphore");
	return semaphore;
}

// On Wayland, a hidden window may get no image at all, and the main loop has other things to do
constexpr uint64_t kAcquireTimeout = 100'000'000; // ns

constexpr VkImageSubresourceRange kColorImage{
	.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
	.levelCount = 1,
	.layerCount = 1,
};

Swapchain::Swapchain(const Device& device, const Surface& surface) : _device(device), _surface(surface)
{
	SelectFormat();
	CreateFrames();
}

Swapchain::~Swapchain()
{
	vkDeviceWaitIdle(_device.Handle());
	DestroyImages();
	vkDestroySwapchainKHR(_device.Handle(), _swapchain, nullptr);
	for (const Frame& frame : _frames)
	{
		vkDestroyFence(_device.Handle(), frame.finished, nullptr);
		vkDestroySemaphore(_device.Handle(), frame.acquired, nullptr);
		vkDestroyCommandPool(_device.Handle(), frame.pool, nullptr);
	}
}

void Swapchain::SelectFormat()
{
	const auto formats = Enumerate<VkSurfaceFormatKHR>(
		vkGetPhysicalDeviceSurfaceFormatsKHR, _device.PhysicalDevice(), _surface.Handle());
	// Not an sRGB format: ImGui's colours are already encoded, and a second encoding would wash them out
	const auto plain = std::ranges::find_if(formats, [](const VkSurfaceFormatKHR& format)
	{
		return format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_R8G8B8A8_UNORM;
	});
	_format = plain != formats.end() ? *plain : formats.at(0);
}

void Swapchain::CreateFrames()
{
	for (Frame& frame : _frames)
	{
		const VkCommandPoolCreateInfo pool{
			.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
			.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
			.queueFamilyIndex = _device.QueueFamily(),
		};
		Check(vkCreateCommandPool(_device.Handle(), &pool, nullptr, &frame.pool), "Creating a command pool");
		const VkCommandBufferAllocateInfo commands{
			.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
			.commandPool = frame.pool,
			.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
			.commandBufferCount = 1,
		};
		Check(vkAllocateCommandBuffers(_device.Handle(), &commands, &frame.commands), "Allocating a command buffer");
		frame.acquired = CreateSemaphore(_device.Handle());
		// Signalled from the start, so the first frame doesn't wait for one that never ran
		const VkFenceCreateInfo fence{
			.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
			.flags = VK_FENCE_CREATE_SIGNALED_BIT,
		};
		Check(vkCreateFence(_device.Handle(), &fence, nullptr, &frame.finished), "Creating a fence");
	}
}

bool Swapchain::Rebuild(VkExtent2D windowSize)
{
	VkSurfaceCapabilitiesKHR capabilities;
	Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(_device.PhysicalDevice(), _surface.Handle(), &capabilities),
		"Querying the surface");
	VkExtent2D extent = capabilities.currentExtent;
	// Wayland leaves the size to the app, which this value says
	if (extent.width == std::numeric_limits<uint32_t>::max())
	{
		extent.width = std::clamp(
			windowSize.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
		extent.height = std::clamp(
			windowSize.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
	}
	if (extent.width == 0 || extent.height == 0)
		return false;

	// One more than the minimum, so the next frame doesn't have to wait for the driver to release an image
	uint32_t imageCount = std::max(kMinImageCount, capabilities.minImageCount + 1);
	if (capabilities.maxImageCount > 0)
		imageCount = std::min(imageCount, capabilities.maxImageCount);

	_device.WaitIdle();
	DestroyImages();
	const VkSwapchainKHR old = _swapchain;
	const VkSwapchainCreateInfoKHR info{
		.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
		.surface = _surface.Handle(),
		.minImageCount = imageCount,
		.imageFormat = _format.format,
		.imageColorSpace = _format.colorSpace,
		.imageExtent = extent,
		.imageArrayLayers = 1,
		.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
		.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.preTransform = capabilities.currentTransform,
		.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
		// Vsync. Every driver supports this mode.
		.presentMode = VK_PRESENT_MODE_FIFO_KHR,
		.clipped = VK_TRUE,
		.oldSwapchain = old,
	};
	VkSwapchainKHR created = VK_NULL_HANDLE;
	Check(vkCreateSwapchainKHR(_device.Handle(), &info, nullptr, &created), "Creating the swapchain");
	vkDestroySwapchainKHR(_device.Handle(), old, nullptr);
	_swapchain = created;
	_extent = extent;
	_windowSize = windowSize;

	for (const VkImage handle : Enumerate<VkImage>(vkGetSwapchainImagesKHR, _device.Handle(), _swapchain))
	{
		Image& image = _images.emplace_back(Image{.image = handle});
		const VkImageViewCreateInfo view{
			.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
			.image = handle,
			.viewType = VK_IMAGE_VIEW_TYPE_2D,
			.format = _format.format,
			.subresourceRange = kColorImage,
		};
		Check(vkCreateImageView(_device.Handle(), &view, nullptr, &image.view), "Creating an image view");
		image.rendered = CreateSemaphore(_device.Handle());
	}
	_needsRebuild = false;
	return true;
}

void Swapchain::DestroyImages()
{
	for (const Image& image : _images)
	{
		vkDestroySemaphore(_device.Handle(), image.rendered, nullptr);
		vkDestroyImageView(_device.Handle(), image.view, nullptr);
	}
	_images.clear();
}

void Swapchain::TransitionImage(VkImageLayout from, VkImageLayout to)
{
	const bool isToDraw = to == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	const VkImageMemoryBarrier2 barrier{
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
		// The same stage that the submission waits in for the image, so the transition comes after that wait
		.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
		.srcAccessMask = isToDraw ? VK_ACCESS_2_NONE : VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
		// Presentation waits for a semaphore that is signalled after this stage, so also after the transition
		.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
		.dstAccessMask = isToDraw
			? VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
			: VK_ACCESS_2_NONE,
		.oldLayout = from,
		.newLayout = to,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = _images[_imageIndex].image,
		.subresourceRange = kColorImage,
	};
	const VkDependencyInfo dependency{
		.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
		.imageMemoryBarrierCount = 1,
		.pImageMemoryBarriers = &barrier,
	};
	vkCmdPipelineBarrier2(_frames[_frameIndex].commands, &dependency);
}

VkCommandBuffer Swapchain::BeginFrame(VkExtent2D windowSize, VkClearColorValue clearColor)
{
	const bool isResized = windowSize.width != _windowSize.width || windowSize.height != _windowSize.height;
	if ((_needsRebuild || isResized) && !Rebuild(windowSize))
		return VK_NULL_HANDLE;

	const Frame& frame = _frames[_frameIndex];
	constexpr uint64_t kForever = std::numeric_limits<uint64_t>::max();
	Check(vkWaitForFences(_device.Handle(), 1, &frame.finished, VK_TRUE, kForever), "Waiting for a frame");
	const VkResult acquired = vkAcquireNextImageKHR(
		_device.Handle(), _swapchain, kAcquireTimeout, frame.acquired, VK_NULL_HANDLE, &_imageIndex);
	if (acquired == VK_TIMEOUT)
		return VK_NULL_HANDLE;
	if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
	{
		_needsRebuild = true;
		return VK_NULL_HANDLE;
	}
	Check(acquired, "Acquiring an image");
	// Still usable, so this frame is drawn first
	if (acquired == VK_SUBOPTIMAL_KHR)
		_needsRebuild = true;

	// Only now that the frame is certain to be submitted: an unsignalled fence would block the next BeginFrame
	Check(vkResetFences(_device.Handle(), 1, &frame.finished), "Resetting a fence");
	Check(vkResetCommandPool(_device.Handle(), frame.pool, 0), "Resetting a command pool");
	const VkCommandBufferBeginInfo begin{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
	};
	Check(vkBeginCommandBuffer(frame.commands, &begin), "Beginning a command buffer");

	TransitionImage(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	const VkRenderingAttachmentInfo color{
		.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
		.imageView = _images[_imageIndex].view,
		.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
		.storeOp = VK_ATTACHMENT_STORE_OP_STORE,
		.clearValue = {.color = clearColor},
	};
	const VkRenderingInfo rendering{
		.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
		.renderArea = {.extent = _extent},
		.layerCount = 1,
		.colorAttachmentCount = 1,
		.pColorAttachments = &color,
	};
	vkCmdBeginRendering(frame.commands, &rendering);
	return frame.commands;
}

void Swapchain::EndFrame()
{
	const Frame& frame = _frames[_frameIndex];
	vkCmdEndRendering(frame.commands);
	TransitionImage(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
	Check(vkEndCommandBuffer(frame.commands), "Ending a command buffer");

	const VkSemaphore rendered = _images[_imageIndex].rendered;
	const VkSemaphoreSubmitInfo wait{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
		.semaphore = frame.acquired,
		.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
	};
	const VkSemaphoreSubmitInfo signal{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
		.semaphore = rendered,
		.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
	};
	const VkCommandBufferSubmitInfo commands{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
		.commandBuffer = frame.commands,
	};
	const VkSubmitInfo2 submit{
		.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
		.waitSemaphoreInfoCount = 1,
		.pWaitSemaphoreInfos = &wait,
		.commandBufferInfoCount = 1,
		.pCommandBufferInfos = &commands,
		.signalSemaphoreInfoCount = 1,
		.pSignalSemaphoreInfos = &signal,
	};
	Check(vkQueueSubmit2(_device.Queue(), 1, &submit, frame.finished), "Submitting a frame");

	const VkPresentInfoKHR present{
		.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
		.waitSemaphoreCount = 1,
		.pWaitSemaphores = &rendered,
		.swapchainCount = 1,
		.pSwapchains = &_swapchain,
		.pImageIndices = &_imageIndex,
	};
	const VkResult presented = vkQueuePresentKHR(_device.Queue(), &present);
	if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR)
		_needsRebuild = true;
	else
		Check(presented, "Presenting a frame");
	_frameIndex = (_frameIndex + 1) % _frames.size();
}

} // namespace gpu
