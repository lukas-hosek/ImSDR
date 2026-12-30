# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(app
	SOURCES App.cpp Session.cpp
	PUBLIC imsdr_ui imsdr_hackrf_panel imsdr_airspy_panel imsdr_rtlsdr_panel imsdr_player_panel imsdr_radio_panel
		imsdr_metop_ahrpt_panel imsdr_recorder_panel imsdr_sdl_audio
	PRIVATE glaze)
