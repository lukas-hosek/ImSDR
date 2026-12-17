# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(radio
	SOURCES RadioChain.cpp RadioModule.cpp RadioProcessor.cpp RadioSettings.cpp
	PUBLIC imsdr_modules
	PRIVATE glaze)
imsdr_add_library(radio_panel SOURCES RadioPanel.cpp PUBLIC imsdr_radio imsdr_panels)
