// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "app/Session.hpp"
#include "audio/SdlAudioOut.hpp"
#include "engine/BookmarkStore.hpp"
#include "engine/Receiver.hpp"
#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "gpu/Surface.hpp"
#include "gpu/Swapchain.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "platform/Window.hpp"
#include "ui/FramePacer.hpp"
#include "ui/ImGuiLayer.hpp"
#include "ui/LiveSpectrum.hpp"
#include "ui/MainView.hpp"
#include "ui/QuitDialog.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace app
{

struct Options
{
	// Check every Vulkan call and report mistakes on stderr. Slow; for development.
	bool vulkanValidation = false;
	std::filesystem::path file; // a recording to open in the player; empty: none
};

// All kinds of modules that ImSDR has, each with its panel
struct ModuleKinds
{
	modules::ModuleRegistry registry;
	modules::PanelRegistry panels;
};

// Owns everything and runs the main loop
class App final
{
public:
	explicit App(const Options& options);

	// Returns when the user has closed the window and everything is finished
	void Run();

private:
	// Also what the options say. Whatever of it can't be read has its defaults.
	void RestoreSession(const Options& options);
	void LoadBookmarks();
	void SaveSession() const;
	void RenderFrame();
	// Doesn't wait for anything. Recordings stay readable, but may lack their last seconds.
	[[noreturn]] static void QuitNow();

	const SessionFile _sessionFile;
	std::vector<std::string> _sessionProblems; // from loading it
	const Session _session; // as it was loaded

	// Each one uses those above it, so they have to be destroyed from the bottom up
	platform::Window _window;
	gpu::Instance _instance;
	gpu::Surface _surface;
	gpu::Device _device;
	gpu::Swapchain _swapchain;
	ui::ImGuiLayer _imgui;
	const ModuleKinds _modules;
	audio::SdlAudioOut _audioOut;
	audio::Mixer _mixer;
	engine::Receiver _receiver;
	engine::BookmarkStore _bookmarks;
	ui::LiveSpectrum _spectrum;
	ui::MainView _mainView;
	ui::QuitDialog _quitDialog;
	ui::FramePacer _framePacer;
};

} // namespace app
