# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(ui
	SOURCES ConverterPicker.cpp FrequencyAxis.cpp ImGuiImage.cpp ImGuiLayer.cpp LiveSpectrum.cpp MainView.cpp
		SourcePicker.cpp SpectrumView.cpp StatusBar.cpp WaterfallPalette.cpp
	PUBLIC imsdr_engine imsdr_platform imsdr_gpu imgui imgui_bevel)
