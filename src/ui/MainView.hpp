// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/BookmarkStore.hpp"
#include "engine/Receiver.hpp"
#include "ui/ConverterPicker.hpp"
#include "ui/DisplayPopover.hpp"
#include "ui/LiveSpectrum.hpp"
#include "ui/OffsetLockKey.hpp"
#include "ui/OpenRefusedDialog.hpp"
#include "ui/PanelHost.hpp"
#include "ui/Sidebar.hpp"
#include "ui/SourcePicker.hpp"
#include "ui/SpectrumBookmarks.hpp"
#include "ui/SpectrumView.hpp"
#include "ui/StatusBar.hpp"
#include "ui/TransportBar.hpp"
#include "ui/ViewState.hpp"

#include <filesystem>
#include <imgui.h>
#include <imgui_bevel/FrequencyDial.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <string>
#include <vector>

namespace ui
{

// The SDR view: top bar, sidebar, spectrum and waterfall, the transport bar of a file, status bar
class MainView final
{
public:
	MainView(const platform::Window& window, const gpu::Device& device, const modules::ModuleRegistry& registry,
		const modules::PanelRegistry& panels, engine::Receiver& receiver, engine::BookmarkStore& bookmarks,
		LiveSpectrum& spectrum);

	// Lays the view out in the given part of the window. It must not assume that this starts at 0, 0: a custom title
	// bar may come above it later.
	void Render(ImVec2 position, ImVec2 size);
	// How many of the display's refreshes each frame waits, as the user set it
	[[nodiscard]] int RefreshesPerFrame() const { return _refreshesPerFrame; }

	// Tells the user why a file wasn't opened
	void ShowRefusedFile(const std::filesystem::path& file, std::string reason);

	// What the session keeps. Set it when the receiver has its modules, as the sidebar has a window for each.
	[[nodiscard]] ViewState GetState() const;
	void SetState(const ViewState& state);

private:
	[[nodiscard]] static float TopBarHeight();
	// mainArea is what lies between the top bar and the status bar
	void RenderTopBar(const ImRect& mainArea);
	void RenderPlayKey();
	void RenderSdrDial();
	void RenderDemodulatorDial();
	// Over a locked dial: which module locks it
	void ExplainLock(const bevel::FrequencyDial& dial, bevel::DialState state) const;
	void RenderDisplayPopover(const ImRect& popoverArea);
	[[nodiscard]] DisplaySettings GetDisplaySettings() const;
	void SetDisplaySettings(const DisplaySettings& settings);
	// Those of the demodulators that can be tuned, in their order, then the recorder's slice
	void CollectBands();
	void ApplyBandAction(const BandAction& action);
	// For the status bar, empty if there is none
	[[nodiscard]] std::string Error() const;

	const platform::Window& _window;
	engine::Receiver& _receiver;
	const engine::BookmarkStore& _bookmarkStore;
	LiveSpectrum& _spectrum;
	bevel::KeyGroup _playKey;
	OpenRefusedDialog _openRefusedDialog;
	SourcePicker _sourcePicker;
	PanelHost _panelHost;
	bevel::FrequencyDial _sdrDial;
	ConverterPicker _converterPicker;
	bevel::FrequencyDial _demodulatorDial{"demodulator"};
	OffsetLockKey _offsetLockKey;
	SpectrumBookmarks _bookmarks;
	DisplayPopover _displayPopover;
	int _refreshesPerFrame = 1;
	Sidebar _sidebar;
	SpectrumView _spectrumView;
	TransportBar _transportBar;
	StatusBar _statusBar;
	std::vector<BandMarker> _bands;
	std::vector<modules::IModule*> _bandOwners; // of each of the bands
};

} // namespace ui
