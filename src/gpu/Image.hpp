// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Buffer.hpp"

namespace gpu
{

// A picture with 8 bits each for red, green, blue and alpha. Compute shaders draw into a buffer, and the picture is
// where fragment shaders see the result.
class Image final
{
public:
	Image(const Device& device, VkExtent2D extent);
	~Image();
	Image(const Image&) = delete;
	Image& operator=(const Image&) = delete;

	// Copies pixels, which compute shaders have written, into the top left corner. They can be a ring of rows, whose top
	// row is firstRow. The rest of the image is undefined afterwards. Everything submitted later sees the result, and
	// may write to pixels again.
	void RecordCopy(VkCommandBuffer commands, const Buffer& pixels, VkExtent2D size, uint32_t firstRow = 0) const;

	[[nodiscard]] VkExtent2D Extent() const noexcept { return _extent; }
	[[nodiscard]] VkImageView View() const noexcept { return _view; }
	[[nodiscard]] VkImage Handle() const noexcept { return _image; }

	// While fragment shaders may read it
	static constexpr VkImageLayout kLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

private:
	const Device& _device;
	const VkExtent2D _extent;
	VkImage _image = VK_NULL_HANDLE;
	VkDeviceMemory _memory = VK_NULL_HANDLE;
	VkImageView _view = VK_NULL_HANDLE;
};

} // namespace gpu
