# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(player SOURCES PlayerSource.cpp FileEnvelope.cpp PUBLIC imsdr_modules imsdr_io PRIVATE glaze)
imsdr_add_library(player_panel SOURCES PlayerPanel.cpp PUBLIC imsdr_player imsdr_panels)
