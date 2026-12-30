# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(panels
	SOURCES AdcMeter.cpp AutomaticSlider.cpp CorrectionKeys.cpp DecimationKeys.cpp FilterSlider.cpp IModulePanel.cpp
		PanelRegistry.cpp PlotDrawing.cpp RailIcons.cpp RecordingRows.cpp RecordingText.cpp SampleRateSlider.cpp
		SdrDeviceRows.cpp SdrText.cpp SnapRow.cpp
	PUBLIC imsdr_modules imgui imgui_bevel)
