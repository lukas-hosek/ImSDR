imsdr_add_library(ui
	SOURCES FrequencyAxis.cpp ImGuiImage.cpp ImGuiLayer.cpp LiveSpectrum.cpp MainView.cpp SpectrumView.cpp
		WaterfallPalette.cpp
	PUBLIC imsdr_modules imsdr_platform imsdr_gpu imgui imgui_bevel)
