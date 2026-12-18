// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/StereoDecoder.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr double kPilotLoopBandwidth = 10; // Hz
// Hz: the pilot near 0 Hz, without the audio, which is at least 4 kHz away
constexpr double kPilotSmoothing = 500;
constexpr double kPilotAverageCutoff = 5; // Hz
// Of the full deviation. Stations send it with 8 to 10%.
constexpr double kNominalPilot = 0.09;
// Stereo begins above the first and ends below the second, so that it doesn't flicker
constexpr double kPilotForStereo = 0.03;
constexpr double kPilotForMono = 0.02;
constexpr double kBlendSeconds = 0.02;

static double ShareOfStep(double cutoff, double stepRate)
{
	return 1 - std::exp(-2 * std::numbers::pi * cutoff / stepRate);
}

StereoDecoder::StereoDecoder(double sampleRate)
	: _sampleRate(sampleRate),
	  _pilotLoop(sampleRate / static_cast<double>(kPieceSamples), kPilotLoopBandwidth),
	  _smoothingShare(ShareOfStep(kPilotSmoothing, sampleRate / static_cast<double>(kPieceSamples))),
	  _averageShare(ShareOfStep(kPilotAverageCutoff, sampleRate / static_cast<double>(kPieceSamples))),
	  _blendStep(static_cast<float>(1 / (kBlendSeconds * sampleRate)))
{
	// The FM demodulator takes the difference from one sample to the next, which weakens higher frequencies a little.
	// The stereo signal is around 38 kHz and the mono signal near 0 Hz, so without this some of each channel would be
	// left in the other one.
	const double turn = std::numbers::pi * 2 * kPilotFrequency / sampleRate;
	_differenceGain = static_cast<float>(turn / std::sin(turn));
	Reset();
}

void StereoDecoder::SetEnabled(bool isEnabled)
{
	_isEnabled = isEnabled;
	if (!isEnabled)
		_isStereo = false;
}

void StereoDecoder::Reset()
{
	_pilotLoop.Reset();
	_pilotLoop.AddFrequency(2 * std::numbers::pi * kPilotFrequency * static_cast<double>(kPieceSamples) / _sampleRate);
	_mixed = 0;
	_position = 0;
	_smoothed = 0;
	_average = 0;
	_isStereo = false;
	_blend = 0;
	StartPiece();
}

void StereoDecoder::StartPiece()
{
	_oscillator = _pilotLoop.Oscillator();
	_rotation = std::polar(1.0, _pilotLoop.Frequency() / static_cast<double>(kPieceSamples));
}

void StereoDecoder::Process(std::span<const float> multiplex, std::complex<float>* channels)
{
	for (size_t i = 0; i < multiplex.size(); ++i)
	{
		const float level = multiplex[i];
		if (!_isEnabled && _blend == 0)
		{
			channels[i] = {level, level};
			continue;
		}
		_mixed += static_cast<double>(level) * std::conj(_oscillator);
		// The stereo signal is on 38 kHz, twice the pilot: 2 sin(2x) = 4 sin(x) cos(x)
		const auto doubled = static_cast<float>(4 * _oscillator.imag() * _oscillator.real());
		_blend = std::clamp(_blend + (_isStereo ? _blendStep : -_blendStep), 0.0f, 1.0f);
		const float difference = _blend * _differenceGain * doubled * level;
		channels[i] = {level + difference, level - difference};
		_oscillator *= _rotation;
		if (++_position == kPieceSamples)
			FinishPiece();
	}
}

void StereoDecoder::FinishPiece()
{
	_position = 0;
	_smoothed += _smoothingShare * (_mixed / static_cast<double>(kPieceSamples) - _smoothed);
	_mixed = 0;
	// A sine near 0 Hz is -j times half its amplitude. Turned back, the pilot is real while the loop follows it.
	const std::complex<double> pilot = std::complex<double>(0, 1) * _smoothed;
	// Compared with the pilot that stations send, so that noise hardly moves the loop. Without a pilot it then stays
	// close enough to find one that comes later at once.
	_pilotLoop.Advance(std::clamp(pilot.imag() / (kNominalPilot / 2), -1.0, 1.0));
	_average += _averageShare * (pilot - _average);

	const double inPhase = 2 * _average.real();
	const double crosswise = 2 * std::abs(_average.imag());
	if (!_isStereo)
		_isStereo = _isEnabled && inPhase > kPilotForStereo && crosswise < inPhase / 2;
	else
		_isStereo = inPhase > kPilotForMono && crosswise < inPhase;
	StartPiece();
}

} // namespace dsp
