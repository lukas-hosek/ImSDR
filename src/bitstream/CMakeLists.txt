# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(bitstream
	SOURCES BrokenFrameDecoder.cpp CcsdsFrameDecoder.cpp ConvolutionalCode.cpp Randomizer.cpp ReedSolomon.cpp
		ViterbiDecoder.cpp
	PUBLIC imsdr_base)
