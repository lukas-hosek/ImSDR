// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/WfmDemodulator.hpp"

#include <algorithm>

namespace dsp
{

constexpr double kDeviation = 75'000;
constexpr double kAudioPassband = 15'000;
constexpr double kPilotFrequency = 19'000;

WfmDemodulator::WfmDemodulator(int maxInputSamples)
	: _fm(kChannelRate, kDeviation), _levels(static_cast<size_t>(maxInputSamples)),
	  _multiplex(static_cast<size_t>(maxInputSamples)),
	  _audioFilter(kChannelRate, kAudioRate, kAudioPassband, kPilotFrequency, maxInputSamples)
{
}

int WfmDemodulator::Process(std::span<const std::complex<float>> channel, std::complex<float>* audio)
{
	_fm.Process(channel, _levels.Data());
	// Mono: both channels
	const std::span<std::complex<float>> multiplex = _multiplex.Span().first(channel.size());
	std::ranges::transform(_levels.Span().first(channel.size()), multiplex.begin(),
		[](float level) { return std::complex<float>(level, level); });
	const int count = _audioFilter.Process(multiplex, audio);
	_deEmphasis.Process(std::span(audio, static_cast<size_t>(count)));
	return count;
}

} // namespace dsp
