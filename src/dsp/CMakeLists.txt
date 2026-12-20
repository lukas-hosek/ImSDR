# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(dsp
	SOURCES AmDemodulator.cpp AutomaticGain.cpp BandFilter.cpp Block.cpp BlockPool.cpp BlockStream.cpp Converter.cpp
		DcBlock.cpp DeEmphasis.cpp DownConverter.cpp Fader.cpp Fft.cpp FilterDesign.cpp FirFilter.cpp FmDemodulator.cpp
		FrequencyShifter.cpp HalfbandDecimator.cpp IqBalancer.cpp IqImbalanceEstimator.cpp NfmDemodulator.cpp
		NoiseBlanker.cpp PeakFilter.cpp PhaseLockedLoop.cpp RdsDecoder.cpp RdsDemodulator.cpp RealToIqConverter.cpp
		Resampler.cpp SampleConversion.cpp SignalLevel.cpp SlidingMinimum.cpp SpectralFilter.cpp Squelch.cpp StereoDecoder.cpp
		StreamReader.cpp ToneSquelch.cpp WfmDemodulator.cpp Window.cpp
	PUBLIC imsdr_base)
