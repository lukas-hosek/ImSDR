# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(metop_ahrpt
	SOURCES MetopAhrptChain.cpp MetopAhrptDecoder.cpp MetopAhrptDecodeThreads.cpp MetopAhrptFrames.cpp
		MetopAhrptMeter.cpp MetopAhrptModule.cpp MetopAhrptProcessor.cpp
	PUBLIC imsdr_modules imsdr_bitstream
	PRIVATE glaze)
imsdr_add_library(metop_ahrpt_panel
	SOURCES MetopAhrptDisplay.cpp MetopAhrptPanel.cpp
	PUBLIC imsdr_metop_ahrpt imsdr_panels)
