// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "app/App.hpp"

#include "base/Paths.hpp"
#include "io/TextFile.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptPanel.hpp"
#include "modules/demods/radio/RadioPanel.hpp"
#include "modules/recorder/BasebandPanel.hpp"
#include "modules/sources/airspy/AirspyPanel.hpp"
#include "modules/sources/hackrf/HackRfPanel.hpp"
#include "modules/sources/player/PlayerPanel.hpp"
#include "modules/sources/rtlsdr/RtlSdrPanel.hpp"
#include "platform/Folders.hpp"

#include <SDL3/SDL_events.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <format>
#include <imgui.h>
#include <imgui_bevel/Style.hpp>
#include <imgui_internal.h>
#include <iterator>
#include <utility>

namespace app
{

constexpr int kMinimizedPollMilliseconds = 100;

static const engine::SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

static ModuleKinds RegisterModules()
{
	ModuleKinds modules;
	RegisterHackRf(modules.registry, modules.panels);
	RegisterAirspy(modules.registry, modules.panels);
	RegisterRtlSdr(modules.registry, modules.panels);
	RegisterPlayer(modules.registry, modules.panels);
	RegisterRadio(modules.registry, modules.panels);
	RegisterMetopAhrpt(modules.registry, modules.panels);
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

static Session LoadSession(const SessionFile& file, std::vector<std::string>& problems)
{
	std::expected<Session, std::string> session = file.Load();
	if (session)
		return std::move(*session);
	problems.push_back(std::move(session.error()));
	return {};
}

// content: what the file has, such as "session". Writing it again would lose what couldn't be read.
static void ReportProblems(
	const std::vector<std::string>& problems, const std::filesystem::path& file, const char* content)
{
	if (problems.empty())
		return;
	for (const std::string& problem : problems)
		std::fprintf(stderr, "imsdr: %s\n", problem.c_str());
	if (const std::filesystem::path copy = io::KeepBrokenCopy(file); !copy.empty())
		std::fprintf(stderr, "imsdr: A copy of the last %s is in %s\n", content, base::ToUtf8(copy).c_str());
}

App::App(const Options& options)
	: _sessionFile(platform::ConfigFolder() / "session.json"), _session(LoadSession(_sessionFile, _sessionProblems)),
	  _window("ImSDR", _session.window),
	  _instance(_window.RequiredVulkanExtensions(), options.vulkanValidation),
	  _surface(_instance, _window.CreateVulkanSurface(_instance.Handle())), _device(_instance, _surface),
	  _swapchain(_device, _surface), _imgui(_window, _instance, _device, _swapchain), _modules(RegisterModules()),
	  _mixer(_audioOut),
	  _receiver(_modules.registry,
		  {.mixer = _mixer, .recordingFolder = platform::DefaultRecordingFolder(),
			  .basebandFolder = platform::DefaultBasebandFolder()},
		  FindFirstSource(_modules.registry)),
	  _bookmarks(platform::ConfigFolder() / "bookmarks.json"), _spectrum(_device),
	  _mainView(_window, _device, _modules.registry, _modules.panels, _receiver, _bookmarks, _spectrum)
{
	_receiver.ConnectSpectrum(_spectrum.Reader());
	RestoreSession(options);
	LoadBookmarks();
}

void App::RestoreSession(const Options& options)
{
	std::vector<std::string> problems = std::move(_sessionProblems);
	if (!_session.receiver.empty())
		std::ranges::move(_receiver.LoadState(_session.receiver), std::back_inserter(problems));
	if (!options.file.empty())
	{
		// Absolute, because the file dialog and the next session use it too
		const std::filesystem::path file = std::filesystem::absolute(options.file);
		if (const std::expected<void, std::string> opened = _receiver.OpenFile(kPlayer, file); !opened)
			_mainView.ShowRefusedFile(file, opened.error());
	}
	// At the first start, or when nothing is left of the session. After the file, so that it starts in the middle of
	// its span.
	const bool hasSession = !_session.receiver.empty() && problems.empty();
	if (!hasSession && _receiver.Demodulators().empty())
		_receiver.AddDemodulator(modules::RadioModule::kTypeId);
	if (!_session.view.empty())
	{
		if (const std::expected<ui::ViewState, std::string> view = ui::ViewStateFromJson(_session.view))
			_mainView.SetState(*view);
		else
			problems.push_back(std::format("The settings of the window can't be read: {}", view.error()));
	}
	ReportProblems(problems, _sessionFile.Path(), "session");
}

void App::LoadBookmarks()
{
	ReportProblems(_bookmarks.Load(), _bookmarks.Path(), "bookmarks");
}

void App::SaveSession() const
{
	const Session session = {_window.GetState(), ui::ViewStateToJson(_mainView.GetState()), _receiver.SaveState()};
	if (const std::expected<void, std::string> result = _sessionFile.Save(session); !result)
		std::fprintf(stderr, "imsdr: The session can't be saved: %s\n", result.error().c_str());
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
			SaveSession();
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
