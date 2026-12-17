// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/DeEmphasis.hpp"
#include "dsp/FmDemodulator.hpp"
#include "dsp/Resampler.hpp"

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
	// Left is the real part, right the imaginary part, and 1 the station's full deviation. Returns how many samples it
	// wrote.
	int Process(std::span<const std::complex<float>> channel, std::complex<float>* audio);

	int MaxOutputSamples() const { return _audioFilter.MaxOutputSamples(); }

private:
	FmDemodulator _fm;
	base::AlignedBuffer<float> _levels;
	base::AlignedBuffer<std::complex<float>> _multiplex;
	Resampler _audioFilter;
	DeEmphasis _deEmphasis{kAudioRate};
};

} // namespace dsp
