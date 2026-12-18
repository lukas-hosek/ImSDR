// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/ToneSquelch.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dsp
{

// Up to the highest tone. A voice starts at 300 Hz, and what is left of it in the transition hardly reaches a tone.
constexpr double kTonePassband = 260;
constexpr double kToneStopband = 600;
// Of the filters of each tone: narrow enough to tell the closest tones apart, 150.0 and 151.4 Hz, and fast enough to
// open within about 0.1 s
constexpr double kToneCutoff = 1.5;
// Of the full deviation: transmitters send the tone with about 10%
constexpr double kLowestTone = 0.02;
// Over every other tone. While the filters rise, a neighbour can come close; once they have, the closest tones are
// 1.9 times apart.
constexpr double kToneMargin = 1.5;

ToneSquelch::ToneSquelch(double sampleRate, int maxInputSamples)
	: _toSlowRate(sampleRate, kRate, kTonePassband, kToneStopband, maxInputSamples),
	  _input(static_cast<size_t>(maxInputSamples)), _slow(static_cast<size_t>(_toSlowRate.MaxOutputSamples())),
	  _share(1 - std::exp(-2 * std::numbers::pi * kToneCutoff / kRate))
{
}

void ToneSquelch::SetTone(std::optional<size_t> index)
{
	// Another tone has to be heard first
	if (index != _tone)
		_isOpen = !index;
	_tone = index;
}

void ToneSquelch::Reset()
{
	_toSlowRate.Reset();
	_phases = {};
	_first = {};
	_second = {};
	_isOpen = !_tone;
}

void ToneSquelch::Process(std::span<const float> demodulated)
{
	std::ranges::transform(demodulated, _input.Data(), [](float level) { return std::complex<float>(level, 0); });
	const int count = _toSlowRate.Process(_input.Span().first(demodulated.size()), _slow.Data());
	for (const std::complex<float> sample : _slow.Span().first(static_cast<size_t>(count)))
		ProcessSlowSample(sample);
}

void ToneSquelch::ProcessSlowSample(std::complex<float> sample)
{
	double strongest = 0;
	double second = 0;
	size_t strongestIndex = 0;
	for (size_t i = 0; i < kCtcssTones.size(); ++i)
	{
		_phases[i] = std::remainder(_phases[i] + kCtcssTones[i] / kRate, 1.0);
		const std::complex<double> oscillator = std::polar(1.0, -2 * std::numbers::pi * _phases[i]);
		const std::complex<double> mixed = std::complex<double>(sample) * oscillator;
		_first[i] += _share * (mixed - _first[i]);
		_second[i] += _share * (_first[i] - _second[i]);
		// Half of a real tone turns the other way, which the filters take away
		const double amplitude = 2 * std::abs(_second[i]);
		if (amplitude > strongest)
		{
			second = strongest;
			strongest = amplitude;
			strongestIndex = i;
		}
		else
			second = std::max(second, amplitude);
	}
	_isOpen = !_tone || (strongestIndex == *_tone && strongest > kLowestTone && strongest > kToneMargin * second);
}

} // namespace dsp
