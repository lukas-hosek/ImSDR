# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(panels
	SOURCES AdcMeter.cpp CorrectionKeys.cpp DecimationKeys.cpp PanelRegistry.cpp RailIcons.cpp RecordingRows.cpp
		RecordingText.cpp SampleRateSlider.cpp SdrDeviceRows.cpp SdrText.cpp
	PUBLIC imsdr_modules imgui imgui_bevel)
