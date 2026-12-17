// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Image.hpp"

#include <imgui.h>
#include <optional>

namespace ui
{

// An image that the GPU draws, and that ImGui can show
class ImGuiImage final
{
public:
	explicit ImGuiImage(const gpu::Device& device) : _device(device) {}
	~ImGuiImage();
	ImGuiImage(const ImGuiImage&) = delete;
	ImGuiImage& operator=(const ImGuiImage&) = delete;

	// Makes the image at least this large. Returns true if it is a new one, which has no content yet. Must not follow a
	// Draw() in the same frame.
	bool Reserve(VkExtent2D size);
	[[nodiscard]] const gpu::Image& Image() const { return *_image; }

	// Draws the top left corner of the image into a rectangle of the screen. size is in the image's pixels.
	void Draw(ImDrawList* draw, ImVec2 min, ImVec2 max, VkExtent2D size, float rounding, ImDrawFlags corners) const;

private:
	void Destroy();

	const gpu::Device& _device;
	std::optional<gpu::Image> _image;
	ImTextureID _texture = ImTextureID_Invalid;
};

} // namespace ui
