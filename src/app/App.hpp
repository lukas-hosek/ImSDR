// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "gpu/Surface.hpp"
#include "gpu/Swapchain.hpp"
#include "platform/Window.hpp"
#include "ui/ImGuiLayer.hpp"
#include "ui/LiveSpectrum.hpp"
#include "ui/MainView.hpp"

namespace app
{

struct Options
{
	// Check every Vulkan call and report mistakes on stderr. Slow; for development.
	bool vulkanValidation = false;
};

// Owns everything and runs the main loop
class App final
{
public:
	explicit App(const Options& options);

	// Returns when the user closes the window
	void Run();

private:
	void RenderFrame();

	// Each one uses those above it, so they have to be destroyed from the bottom up
	platform::Window _window;
	gpu::Instance _instance;
	gpu::Surface _surface;
	gpu::Device _device;
	gpu::Swapchain _swapchain;
	ui::ImGuiLayer _imgui;
	ui::LiveSpectrum _spectrum;
	ui::MainView _mainView;
};

} // namespace app
