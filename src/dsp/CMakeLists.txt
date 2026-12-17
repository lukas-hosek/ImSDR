# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(dsp
	SOURCES BandFilter.cpp Block.cpp BlockPool.cpp BlockStream.cpp Converter.cpp DcBlock.cpp DeEmphasis.cpp
		DownConverter.cpp FilterDesign.cpp FmDemodulator.cpp FrequencyShifter.cpp HalfbandDecimator.cpp
		Resampler.cpp SampleConversion.cpp SignalLevel.cpp StreamReader.cpp WfmDemodulator.cpp Window.cpp
	PUBLIC imsdr_base)
