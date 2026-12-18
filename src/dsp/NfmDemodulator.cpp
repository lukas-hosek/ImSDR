// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/NfmDemodulator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr double kNfmDeviation = 5'000;
// Of all two-way radios, which pre-emphasise a voice at 6 dB per octave
constexpr double kNfmDeEmphasis = 750e-6;
// Where the strength of a tone is the same with and without the de-emphasis, by convention
constexpr double kNfmReferenceTone = 1'000;
constexpr double kVoiceLowest = 300;
constexpr double kVoiceHighest = 3'000;
// Short, because tone squelch uses tones up to 254 Hz
constexpr double kNfmAudioTransition = 100;

NfmDemodulator::NfmDemodulator(int maxInputSamples)
	: _fm(kSampleRate, kNfmDeviation), _audioFilter(kSampleRate, kNfmAudioTransition, maxInputSamples),
	  _levels(static_cast<size_t>(maxInputSamples)), _audio(static_cast<size_t>(maxInputSamples))
{
	UpdateAudioFilter();
}

void NfmDemodulator::SetChannelEdge(double hz)
{
	_channelEdge = hz;
	UpdateAudioFilter();
}

void NfmDemodulator::SetDeEmphasis(bool isOn)
{
	_hasDeEmphasis = isOn;
	_deEmphasis.SetTimeConstant(isOn ? kNfmDeEmphasis : 0);
	UpdateAudioFilter();
}

void NfmDemodulator::SetSubAudioCut(bool isOn)
{
	_cutsSubAudio = isOn;
	UpdateAudioFilter();
}

void NfmDemodulator::UpdateAudioFilter()
{
	const double highest = _hasDeEmphasis ? std::min(kVoiceHighest, _channelEdge) : _channelEdge;
	// The filter is complex, so cutting the lowest tones leaves only those that turn the other way
	_audioFilter.SetEdges(_cutsSubAudio ? kVoiceLowest : -highest, highest);
	// Half of a real signal turns the other way, and that half was cut together with the lowest tones
	const double referenceGain =
		_hasDeEmphasis ? std::hypot(1, 2 * std::numbers::pi * kNfmReferenceTone * kNfmDeEmphasis) : 1;
	_gain = static_cast<float>(_cutsSubAudio ? 2 * referenceGain : referenceGain);
}

void NfmDemodulator::Process(std::span<const std::complex<float>> channel, float* audio)
{
	_fm.Process(channel, _levels.Data());
	_demodulatedSamples = channel.size();
	const std::span<std::complex<float>> filtered = _audio.Span().first(channel.size());
	std::ranges::copy(_levels.Span().first(channel.size()), filtered.begin());
	_deEmphasis.Process(filtered);
	_audioFilter.Process(filtered);
	std::ranges::transform(filtered, audio, [this](std::complex<float> sample) { return _gain * sample.real(); });
}

void NfmDemodulator::Reset() { _audioFilter.Reset(); }

} // namespace dsp
