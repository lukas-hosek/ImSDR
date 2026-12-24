// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/WfmDemodulator.hpp"

namespace dsp
{

constexpr double kDeviation = 75'000;
constexpr double kAudioPassband = 15'000;
// Before the audio's filter, which has to be steep and is much shorter at a low rate
constexpr int kAudioDecimation = 4;

WfmDemodulator::WfmDemodulator(int maxInputSamples)
	: _fm(kChannelRate, kDeviation), _levels(static_cast<size_t>(maxInputSamples)),
	  _channels(static_cast<size_t>(maxInputSamples)),
	  // The pilot tone is in the stopband, and so is what is left of the stereo signal and of RDS
	  _audioDecimator(kChannelRate, kAudioDecimation, StereoDecoder::kPilotFrequency),
	  _audioFilter(kChannelRate / kAudioDecimation, kAudioRate, kAudioPassband, StereoDecoder::kPilotFrequency,
		  maxInputSamples / kAudioDecimation + 1),
	  _decimated(static_cast<size_t>(maxInputSamples / kAudioDecimation + 1))
{
}

int WfmDemodulator::Process(std::span<const std::complex<float>> channel, std::complex<float>* audio)
{
	_multiplexSamples = channel.size();
	_fm.Process(channel, _levels.Data());
	_stereo.Process(Multiplex(), _channels.Data());
	const int decimated = _audioDecimator.Process(_channels.Span().first(channel.size()), _decimated.Data());
	const int count = _audioFilter.Process(_decimated.Span().first(static_cast<size_t>(decimated)), audio);
	_deEmphasis.Process(std::span(audio, static_cast<size_t>(count)));
	return count;
}

void WfmDemodulator::Reset() { _stereo.Reset(); }

} // namespace dsp
