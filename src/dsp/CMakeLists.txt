# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(dsp
	SOURCES AmDemodulator.cpp AutomaticGain.cpp BandFilter.cpp Block.cpp BlockPool.cpp BlockStream.cpp
		CarrierSearch.cpp Converter.cpp DcBlock.cpp DeEmphasis.cpp DecimationFilter.cpp Decimator.cpp
		DownConverter.cpp Fader.cpp FastConvolver.cpp Fft.cpp FilterDesign.cpp FirFilter.cpp FmDemodulator.cpp
		FrequencyShifter.cpp HalfbandDecimator.cpp Interpolator.cpp IqBalancer.cpp IqImbalanceEstimator.cpp
		MarkerCorrelator.cpp MarkerPath.cpp NfmDemodulator.cpp NoiseBlanker.cpp PatternSuppressor.cpp
		PeakFilter.cpp PhaseLockedLoop.cpp PhaseTracker.cpp PowerNormalizer.cpp RdsDecoder.cpp
		RdsDemodulator.cpp RealToIqConverter12Bit.cpp RealToIqFilter12Bit.cpp Resampler.cpp SampleConversion.cpp
		SignalLevel.cpp SlidingMinimum.cpp SpectralFilter.cpp Squelch.cpp StereoDecoder.cpp StreamReader.cpp
		SymbolEqualizer.cpp ToneSquelch.cpp WfmDemodulator.cpp Window.cpp
	PUBLIC imsdr_base)

# At -O3, GCC keeps what this filter has loaded for the next step, and then runs out of registers: a quarter slower
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	set_source_files_properties(RealToIqFilter12Bit.cpp PROPERTIES COMPILE_OPTIONS -fno-predictive-commoning)
endif()
