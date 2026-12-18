// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/WfmDemodulator.hpp"

namespace dsp
{

constexpr double kDeviation = 75'000;
constexpr double kAudioPassband = 15'000;

WfmDemodulator::WfmDemodulator(int maxInputSamples)
	: _fm(kChannelRate, kDeviation), _levels(static_cast<size_t>(maxInputSamples)),
	  _channels(static_cast<size_t>(maxInputSamples)),
	  // The pilot tone is in the stopband, and so is what is left of the stereo signal and of RDS
	  _audioFilter(kChannelRate, kAudioRate, kAudioPassband, StereoDecoder::kPilotFrequency, maxInputSamples)
{
}

int WfmDemodulator::Process(std::span<const std::complex<float>> channel, std::complex<float>* audio)
{
	_multiplexSamples = channel.size();
	_fm.Process(channel, _levels.Data());
	_stereo.Process(Multiplex(), _channels.Data());
	const int count = _audioFilter.Process(_channels.Span().first(channel.size()), audio);
	_deEmphasis.Process(std::span(audio, static_cast<size_t>(count)));
	return count;
}

void WfmDemodulator::Reset() { _stereo.Reset(); }

} // namespace dsp
