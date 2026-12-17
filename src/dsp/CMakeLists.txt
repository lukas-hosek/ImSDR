# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(dsp
	SOURCES Block.cpp BlockPool.cpp BlockStream.cpp Converter.cpp DcBlock.cpp FilterDesign.cpp HalfbandDecimator.cpp
		SampleConversion.cpp StreamReader.cpp
	PUBLIC imsdr_base)
