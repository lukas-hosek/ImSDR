// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"
#include "ui/LiveSpectrum.hpp"
#include "ui/SourcePicker.hpp"
#include "ui/SpectrumView.hpp"
#include "ui/StatusBar.hpp"

#include <imgui.h>
#include <imgui_bevel/KeyGroup.hpp>

namespace ui
{

// The SDR view: top bar, spectrum and waterfall, status bar
class MainView final
{
public:
	MainView(const platform::Window& window, const gpu::Device& device, const modules::ModuleRegistry& registry,
		engine::Receiver& receiver, LiveSpectrum& spectrum);

	// Lays the view out in the given part of the window. It must not assume that this starts at 0, 0: a custom title
	// bar may come above it later.
	void Render(ImVec2 position, ImVec2 size);

private:
	void RenderTopBar();
	void RenderPlayKey();

	engine::Receiver& _receiver;
	LiveSpectrum& _spectrum;
	bevel::KeyGroup _playKey;
	SourcePicker _sourcePicker;
	SpectrumView _spectrumView;
	StatusBar _statusBar;
};

} // namespace ui
