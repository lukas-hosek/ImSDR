// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Device.hpp"
#include "gpu/Surface.hpp"

#include <array>
#include <vector>

namespace gpu
{

// The window's images, and the commands and synchronisation to draw one frame after another into them
class Swapchain final
{
public:
	Swapchain(const Device& device, const Surface& surface);
	~Swapchain();
	Swapchain(const Swapchain&) = delete;
	Swapchain& operator=(const Swapchain&) = delete;

	// Starts a frame that draws over the whole window, cleared to clearColor. windowSize is in pixels; the images
	// follow it. Returns the command buffer to record into, or VK_NULL_HANDLE when there is nothing to draw to at the
	// moment: then skip the frame and don't call EndFrame().
	[[nodiscard]] VkCommandBuffer BeginFrame(VkExtent2D windowSize, VkClearColorValue clearColor);
	// Submits the frame and shows it
	void EndFrame();

	[[nodiscard]] VkFormat Format() const noexcept { return _format.format; }
	[[nodiscard]] uint32_t ImageCount() const noexcept { return static_cast<uint32_t>(_images.size()); }

	// How many images it asks the driver for at least
	static constexpr uint32_t kMinImageCount = 2;

private:
	struct Image
	{
		VkImage image = VK_NULL_HANDLE;
		VkImageView view = VK_NULL_HANDLE;
		// Belongs to the image and not to the frame: presentation may hold it until the image is acquired again
		VkSemaphore rendered = VK_NULL_HANDLE;
	};

	// What the CPU records while the GPU may still work on the previous frame
	struct Frame
	{
		VkCommandPool pool = VK_NULL_HANDLE;
		VkCommandBuffer commands = VK_NULL_HANDLE;
		VkSemaphore acquired = VK_NULL_HANDLE;
		VkFence finished = VK_NULL_HANDLE;
	};

	void SelectFormat();
	void CreateFrames();
	// False when the window has no area, as when it is minimised
	bool Rebuild(VkExtent2D windowSize);
	void DestroyImages();
	void TransitionImage(VkImageLayout from, VkImageLayout to);

	const Device& _device;
	const Surface& _surface;
	VkSurfaceFormatKHR _format{};
	VkSwapchainKHR _swapchain = VK_NULL_HANDLE;
	VkExtent2D _extent{};
	// The size that the swapchain was last built for. The surface may have chosen another one for _extent.
	VkExtent2D _windowSize{};
	bool _needsRebuild = true;
	std::vector<Image> _images;
	uint32_t _imageIndex = 0;
	std::array<Frame, 2> _frames;
	size_t _frameIndex = 0;
};

} // namespace gpu
