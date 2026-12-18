// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "app/App.hpp"

#include "modules/demods/radio/RadioPanel.hpp"
#include "modules/recorder/BasebandPanel.hpp"
#include "modules/sources/hackrf/HackRfPanel.hpp"
#include "modules/sources/player/PlayerPanel.hpp"
#include "platform/Folders.hpp"

#include <SDL3/SDL_events.h>
#include <chrono>
#include <cstdlib>
#include <imgui.h>
#include <imgui_bevel/Style.hpp>
#include <imgui_internal.h>

namespace app
{

// At 1x scale: the size that the UI is designed for
constexpr int kWindowWidth = 1440;
constexpr int kWindowHeight = 900;
constexpr int kMinimizedPollMilliseconds = 100;

static const engine::SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

static ModuleKinds RegisterModules()
{
	ModuleKinds modules;
	RegisterHackRf(modules.registry, modules.panels);
	RegisterPlayer(modules.registry, modules.panels);
	RegisterRadio(modules.registry, modules.panels);
	RegisterBasebandRecorder(modules.panels);
	return modules;
}

// The first SDR that is plugged in, or else the player
static engine::SourceId FindFirstSource(const modules::ModuleRegistry& registry)
{
	for (const std::unique_ptr<modules::ISourceProvider>& provider : registry.Sources())
	{
		const std::vector<modules::SourceDevice> devices = provider->Devices();
		if (!provider->PlaysFiles() && !devices.empty())
			return {std::string(provider->TypeId()), devices.front().id};
	}
	return kPlayer;
}

App::App(const Options& options)
	: _window("ImSDR", kWindowWidth, kWindowHeight),
	  _instance(_window.RequiredVulkanExtensions(), options.vulkanValidation),
	  _surface(_instance, _window.CreateVulkanSurface(_instance.Handle())), _device(_instance, _surface),
	  _swapchain(_device, _surface), _imgui(_window, _instance, _device, _swapchain), _modules(RegisterModules()),
	  _mixer(_audioOut),
	  _receiver(_modules.registry, {.mixer = _mixer, .recordingFolder = platform::DefaultRecordingFolder()},
		  FindFirstSource(_modules.registry)),
	  _spectrum(_device),
	  _mainView(_window, _device, _modules.registry, _modules.panels, _receiver, _spectrum)
{
	_receiver.ConnectSpectrum(_spectrum.Reader());
	if (!options.file.empty())
		// Absolute, because the file dialog and the saved session use it too
		_receiver.OpenFile(kPlayer, std::filesystem::absolute(options.file));
	// After the file, so that it starts in the middle of its span
	_receiver.AddDemodulator(modules::RadioModule::kTypeId);
}

void App::Run()
{
	_window.Show();
	while (!_receiver.IsClosed())
	{
		SDL_Event event;
		while (_window.PollEvent(event))
			_imgui.ProcessEvent(event);
		if (_window.TakeCloseRequest())
		{
			if (_receiver.IsClosing())
				QuitNow();
			_receiver.Close();
		}

		_receiver.Update();
		_spectrum.SetSource(_receiver.ActiveSource(), _receiver.Converter());
		_spectrum.Update();
		// Nothing is presented while minimised, so vsync wouldn't slow the loop down
		const ui::FramePacer::Clock::time_point now = ui::FramePacer::Clock::now();
		const float refreshRate = _window.RefreshRate();
		if (_window.IsMinimized())
			_window.WaitForEvent(kMinimizedPollMilliseconds);
		else if (_framePacer.IsTimeToDraw(now, refreshRate, _mainView.RefreshesPerFrame()))
			RenderFrame();
		else
		{
			const auto wait = std::chrono::ceil<std::chrono::milliseconds>(_framePacer.TimeToWait(now, refreshRate));
			_window.WaitForEvent(static_cast<int>(wait.count()));
		}
	}
	// ImGui's buffers are destroyed before the swapchain, and the GPU may still draw from them
	_device.WaitIdle();
}

void App::QuitNow()
{
	// Destructors would wait for the threads
	std::_Exit(0);
}

void App::RenderFrame()
{
	_imgui.BeginFrame();
	const ImGuiViewport* const viewport = ImGui::GetMainViewport();
	_mainView.Render(viewport->WorkPos, viewport->WorkSize);
	if (_receiver.IsClosing() &&
		_quitDialog.Render(ImRect(viewport->WorkPos, viewport->WorkPos + viewport->WorkSize),
			_receiver.FinishingRecordings()))
		QuitNow();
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
