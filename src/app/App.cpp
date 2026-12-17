// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "app/App.hpp"

#include <SDL3/SDL_events.h>
#include <imgui.h>
#include <imgui_bevel/Style.hpp>

namespace app
{

// At 1x scale: the size that the UI is designed for
constexpr int kWindowWidth = 1440;
constexpr int kWindowHeight = 900;
constexpr int kMinimizedPollMilliseconds = 100;

App::App(const Options& options)
	: _window("ImSDR", kWindowWidth, kWindowHeight),
	  _instance(_window.RequiredVulkanExtensions(), options.vulkanValidation),
	  _surface(_instance, _window.CreateVulkanSurface(_instance.Handle())), _device(_instance, _surface),
	  _swapchain(_device, _surface), _imgui(_window, _instance, _device, _swapchain), _spectrum(_device),
	  _mainView(_device, _spectrum)
{
}

void App::Run()
{
	_window.Show();
	while (!_window.IsCloseRequested())
	{
		SDL_Event event;
		while (_window.PollEvent(event))
			_imgui.ProcessEvent(event);

		_spectrum.Update();
		// Nothing is presented while minimised, so vsync wouldn't slow the loop down
		if (_window.IsMinimized())
			_window.WaitForEvent(kMinimizedPollMilliseconds);
		else
			RenderFrame();
	}
	// ImGui's buffers are destroyed before the swapchain, and the GPU may still draw from them
	_device.WaitIdle();
}

void App::RenderFrame()
{
	_imgui.BeginFrame();
	const ImGuiViewport* const viewport = ImGui::GetMainViewport();
	_mainView.Render(viewport->WorkPos, viewport->WorkSize);
	_imgui.EndFrame();

	const ImVec4 background = ImGui::ColorConvertU32ToFloat4(bevel::GetStyle().colors.background);
	const VkCommandBuffer commands = _swapchain.BeginFrame(
		_window.PixelSize(), {.float32 = {background.x, background.y, background.z, background.w}});
	if (commands == VK_NULL_HANDLE)
		return;
	_imgui.Draw(commands);
	_swapchain.EndFrame();
}

} // namespace app
