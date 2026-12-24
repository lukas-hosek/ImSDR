// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/DeEmphasis.hpp"
#include "dsp/Decimator.hpp"
#include "dsp/FmDemodulator.hpp"
#include "dsp/Resampler.hpp"
#include "dsp/StereoDecoder.hpp"

#include <complex>
#include <span>

namespace dsp
{

// Turns the channel of an FM broadcast station into audio
class WfmDemodulator final
{
public:
	// Of the channel. A multiple of the audio's rate, with room for what the station's deviation leaves in it.
	static constexpr double kChannelRate = 384'000;
	static constexpr double kAudioRate = 48'000;

	explicit WfmDemodulator(int maxInputSamples);

	void SetDeEmphasis(double seconds) { _deEmphasis.SetTimeConstant(seconds); }
	void SetStereo(bool isOn) { _stereo.SetEnabled(isOn); }
	bool IsStereo() const { return _stereo.IsStereo(); }
	// Left is the real part, right the imaginary part, and 1 the station's full deviation. Returns how many samples it
	// wrote.
	int Process(std::span<const std::complex<float>> channel, std::complex<float>* audio);
	// Of the last call: the demodulated signal with everything the station sends, at the channel's rate
	std::span<const float> Multiplex() const { return _levels.Span().first(_multiplexSamples); }
	void Reset(); // starts again from nothing, with a step in the audio if it was in stereo

	int MaxOutputSamples() const { return _audioFilter.MaxOutputSamples(); }

private:
	FmDemodulator _fm;
	base::AlignedBuffer<float> _levels;
	size_t _multiplexSamples = 0;
	StereoDecoder _stereo{kChannelRate};
	base::AlignedBuffer<std::complex<float>> _channels;
	Decimator _audioDecimator;
	Resampler _audioFilter;
	base::AlignedBuffer<std::complex<float>> _decimated;
	DeEmphasis _deEmphasis{kAudioRate};
};

} // namespace dsp
