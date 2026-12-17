# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(dsp
	SOURCES Block.cpp BlockPool.cpp BlockStream.cpp Converter.cpp DcBlock.cpp FilterDesign.cpp HalfbandDecimator.cpp
		Resampler.cpp SampleConversion.cpp SignalLevel.cpp StreamReader.cpp Window.cpp
	PUBLIC imsdr_base)
