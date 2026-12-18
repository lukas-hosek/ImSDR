# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(ui
	SOURCES BandOverlay.cpp ConverterPicker.cpp DisplayPopover.cpp Drawing.cpp FramePacer.cpp FrequencyAxis.cpp
		HealthTooltip.cpp ImGuiImage.cpp ImGuiLayer.cpp LiveSpectrum.cpp MainView.cpp ModuleWindow.cpp PanelHost.cpp
		QuitDialog.cpp RecordingLook.cpp Sidebar.cpp SourcePicker.cpp SpectrumView.cpp StatusBar.cpp TransportBar.cpp
		ViewState.cpp WaterfallPalette.cpp
	PUBLIC imsdr_engine imsdr_panels imsdr_platform imsdr_gpu imgui imgui_bevel
	PRIVATE glaze)
