// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ImGuiImage.hpp"

#include <algorithm>
#include <imgui_impl_vulkan.h>

namespace ui
{

// Dragging a splitter changes the size with every frame, but then needs a new image only now and then
constexpr uint32_t kSizeStep = 256;

static uint32_t RoundedUp(uint32_t size) { return (size + kSizeStep - 1) / kSizeStep * kSizeStep; }

ImGuiImage::~ImGuiImage() { Destroy(); }

void ImGuiImage::Destroy()
{
	if (!_image)
		return;
	// Earlier frames may still show it. Not WaitIdle(), which throws if the GPU is lost.
	vkDeviceWaitIdle(_device.Handle());
	ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(_texture));
	_image.reset();
}

bool ImGuiImage::Reserve(VkExtent2D size)
{
	if (_image && size.width <= _image->Extent().width && size.height <= _image->Extent().height)
		return false;
	VkExtent2D extent{RoundedUp(size.width), RoundedUp(size.height)};
	if (_image)
	{
		extent.width = std::max(extent.width, _image->Extent().width);
		extent.height = std::max(extent.height, _image->Extent().height);
	}
	Destroy();
	_image.emplace(_device, extent);
	_texture = reinterpret_cast<ImTextureID>(ImGui_ImplVulkan_AddTexture(_image->View(), gpu::Image::kLayout));
	return true;
}

void ImGuiImage::Draw(
	ImDrawList* draw, ImVec2 min, ImVec2 max, VkExtent2D size, float rounding, ImDrawFlags corners) const
{
	const ImVec2 end(static_cast<float>(size.width) / static_cast<float>(_image->Extent().width),
		static_cast<float>(size.height) / static_cast<float>(_image->Extent().height));
	draw->AddImageRounded(_texture, min, max, ImVec2(0, 0), end, IM_COL32_WHITE, rounding, corners);
}

} // namespace ui
