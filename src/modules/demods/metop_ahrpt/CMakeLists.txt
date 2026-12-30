# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(metop_ahrpt
	SOURCES MetopAhrptChain.cpp MetopAhrptDecoder.cpp MetopAhrptFrames.cpp MetopAhrptMeter.cpp MetopAhrptModule.cpp
		MetopAhrptProcessor.cpp
	PUBLIC imsdr_modules imsdr_bitstream
	PRIVATE glaze)
