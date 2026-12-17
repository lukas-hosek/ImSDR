// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "gpu/Swapchain.hpp"
#include "platform/Window.hpp"

namespace ui
{

// Dear ImGui's context and its SDL3 and Vulkan backends
class ImGuiLayer final
{
public:
	ImGuiLayer(const platform::Window& window, const gpu::Instance& instance, const gpu::Device& device,
		const gpu::Swapchain& swapchain);
	~ImGuiLayer();
	ImGuiLayer(const ImGuiLayer&) = delete;
	ImGuiLayer& operator=(const ImGuiLayer&) = delete;

	void ProcessEvent(const SDL_Event& event);
	// ImGui calls that build the UI go between these two
	void BeginFrame();
	void EndFrame();
	// Draws what the last frame built
	void Draw(VkCommandBuffer commands);
};

} // namespace ui
