imsdr_add_library(ui
	SOURCES FrequencyAxis.cpp ImGuiImage.cpp ImGuiLayer.cpp LiveSpectrum.cpp MainView.cpp SourcePicker.cpp
		SpectrumView.cpp StatusBar.cpp WaterfallPalette.cpp
	PUBLIC imsdr_engine imsdr_platform imsdr_gpu imgui imgui_bevel)
