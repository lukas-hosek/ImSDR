// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/BandFilter.hpp"
#include "dsp/DeEmphasis.hpp"
#include "dsp/FmDemodulator.hpp"

#include <complex>
#include <span>

namespace dsp
{

// Turns the channel of a two-way radio, such as a walkie-talkie, into audio
class NfmDemodulator final
{
public:
	static constexpr double kSampleRate = 48'000; // of the channel and of the audio

	explicit NfmDemodulator(int maxInputSamples);

	// The highest frequency that the channel's filter lets through, from the middle. Beyond it there is only noise.
	void SetChannelEdge(double hz);
	// Weakens the high tones as much as the transmitter amplified them, and keeps only what a voice needs: up to 3 kHz
	void SetDeEmphasis(bool isOn);
	// Cuts what is below 300 Hz, such as the tones of a tone squelch
	void SetSubAudioCut(bool isOn);

	// 1 is a deviation of 5 kHz
	void Process(std::span<const std::complex<float>> channel, float* audio);
	// For another signal
	void Reset();

private:
	void UpdateAudioFilter();

	FmDemodulator _fm;
	DeEmphasis _deEmphasis{kSampleRate};
	BandFilter _audioFilter;
	base::AlignedBuffer<float> _levels;
	base::AlignedBuffer<std::complex<float>> _audio;
	double _channelEdge = 6'250;
	bool _hasDeEmphasis = false;
	bool _cutsSubAudio = false;
	float _gain = 1;
};

} // namespace dsp
