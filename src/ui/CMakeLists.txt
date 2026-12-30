# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(ui
	SOURCES BandOverlay.cpp BookmarkPopover.cpp BookmarkTags.cpp ConstellationView.cpp ConverterPicker.cpp
		DisplayPopover.cpp Drawing.cpp FramePacer.cpp FrequencyAxis.cpp HealthTooltip.cpp ImGuiImage.cpp ImGuiLayer.cpp
		LiveSpectrum.cpp MainView.cpp ModuleWindow.cpp OffsetLockKey.cpp OpenRefusedDialog.cpp PanelHost.cpp
		PlaceBookmarks.cpp QuitDialog.cpp RecordingLook.cpp Sidebar.cpp SourcePicker.cpp SpectrumBookmarks.cpp
		SpectrumNavigation.cpp SpectrumView.cpp StatusBar.cpp TransportBar.cpp ViewState.cpp WaterfallPalette.cpp
	PUBLIC imsdr_engine imsdr_panels imsdr_platform imsdr_gpu imgui imgui_bevel
	PRIVATE glaze)
