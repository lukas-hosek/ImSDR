// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ImGuiLayer.hpp"

#include "gpu/Check.hpp"

#include <algorithm>
#include <imgui.h>
#include <imgui_bevel/DefaultFonts.hpp>
#include <imgui_bevel/Style.hpp>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

namespace ui
{

ImGuiLayer::ImGuiLayer(const platform::Window& window, const gpu::Instance& instance, const gpu::Device& device,
	const gpu::Swapchain& swapchain)
{
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	// The app saves its own state
	ImGui::GetIO().IniFilename = nullptr;
	bevel::LoadDefaultFonts();
	ImGuiStyle& style = ImGui::GetStyle();
	// Lines the options of a combo box up with the text in its field
	style.FramePadding.x = 8.0f;
	// Clear of the edges of a list's or popover's frame
	style.ScrollbarPadding = 4.0f;
	style.ScaleAllSizes(window.UiScale());
	style.FontSizeBase = bevel::GetStyle().fonts.bodySize;
	style.FontScaleDpi = window.UiScale();

	ImGui_ImplSDL3_InitForVulkan(window.Handle());
	const VkFormat format = swapchain.Format();
	ImGui_ImplVulkan_InitInfo info{};
	info.ApiVersion = gpu::kApiVersion;
	info.Instance = instance.Handle();
	info.PhysicalDevice = device.PhysicalDevice();
	info.Device = device.Handle();
	info.QueueFamily = device.QueueFamily();
	info.Queue = device.Queue();
	info.DescriptorPoolSize = 64;
	info.MinImageCount = gpu::Swapchain::kMinImageCount;
	// The swapchain may not exist yet. The backend only needs as many buffers as there are frames in flight.
	info.ImageCount = std::max(swapchain.ImageCount(), gpu::Swapchain::kMinImageCount);
	info.UseDynamicRendering = true;
	info.PipelineInfoMain.PipelineRenderingCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
		.colorAttachmentCount = 1,
		.pColorAttachmentFormats = &format,
	};
	info.CheckVkResultFn = [](VkResult result) { gpu::Check(result, "Drawing the UI"); };
	ImGui_ImplVulkan_Init(&info);
}

ImGuiLayer::~ImGuiLayer()
{
	ImGui_ImplVulkan_Shutdown();
	ImGui_ImplSDL3_Shutdown();
	ImGui::DestroyContext();
}

void ImGuiLayer::ProcessEvent(const SDL_Event& event) { ImGui_ImplSDL3_ProcessEvent(&event); }

void ImGuiLayer::BeginFrame()
{
	ImGui_ImplVulkan_NewFrame();
	ImGui_ImplSDL3_NewFrame();
	ImGui::NewFrame();
}

void ImGuiLayer::EndFrame() { ImGui::Render(); }

void ImGuiLayer::Draw(VkCommandBuffer commands) { ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commands); }

} // namespace ui
