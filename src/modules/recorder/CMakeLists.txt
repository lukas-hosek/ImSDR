# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(recorder
	SOURCES BasebandProcessor.cpp BasebandRecorder.cpp
	PUBLIC imsdr_modules
	PRIVATE glaze)
imsdr_add_library(recorder_panel SOURCES BasebandPanel.cpp PUBLIC imsdr_recorder imsdr_panels)
