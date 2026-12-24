// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/AmDemodulator.hpp"

#include "dsp/Magnitude.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr double kCarrierAverageCutoff = 5; // Hz, far enough below the lowest tones
constexpr double kCarrierWindow = 0.02; // seconds
// A carrier that jumps would click in the audio, so it slides over a few ms
constexpr double kCarrierJumpCutoff = 200; // Hz
constexpr double kCarrierJumpSeconds = 0.005;
constexpr double kCarrierLoopBandwidth = 30; // Hz
constexpr double kCarrierSearchBandwidth = 500; // Hz

static double ToShare(double cutoff, double sampleRate)
{
	return 1 - std::exp(-2 * std::numbers::pi * cutoff / sampleRate);
}

AmDemodulator::AmDemodulator(double sampleRate)
	: _averageShare(ToShare(kCarrierAverageCutoff, sampleRate)),
	  _windowSamples(static_cast<int>(kCarrierWindow * sampleRate)),
	  _jumpShare(ToShare(kCarrierJumpCutoff, sampleRate)),
	  _jumpSamples(static_cast<int>(kCarrierJumpSeconds * sampleRate)), _loop(sampleRate, kCarrierLoopBandwidth),
	  _smoothingShare(ToShare(kCarrierSearchBandwidth, sampleRate))
{
}

void AmDemodulator::SetSynchronous(bool isSynchronous)
{
	if (isSynchronous == _isSynchronous)
		return;
	_isSynchronous = isSynchronous;
	Reset();
}

void AmDemodulator::Reset()
{
	_firstAverage = 0;
	_carrier = 0;
	_jumpSamplesLeft = 0;
	_strength = 0;
	_loop.Reset();
	_smoothed = 0;
	_position = 0;
	_detectedSum = 0;
	_strengthSum = 0;
	_turnSum = 0;
}

void AmDemodulator::Process(std::span<const std::complex<float>> samples, float* audio, float* levels)
{
	for (size_t i = 0; i < samples.size(); ++i)
	{
		const double detected = Detect(samples[i]);
		_firstAverage += _averageShare * (detected - _firstAverage);
		const double share = _jumpSamplesLeft > 0 ? _jumpShare : _averageShare;
		_jumpSamplesLeft = std::max(_jumpSamplesLeft - 1, 0);
		_carrier += share * (_firstAverage - _carrier);
		audio[i] = static_cast<float>(detected - _carrier);
		// Full modulation doubles the signal. It is stronger than that only while the average hasn't caught up.
		levels[i] = static_cast<float>(std::max(_carrier, std::abs(detected) / 2));

		_detectedSum += detected;
		_strengthSum += Magnitude(samples[i]);
		if (++_position == _windowSamples)
			FinishWindow();
	}
}

double AmDemodulator::Detect(std::complex<double> sample)
{
	if (!_isSynchronous)
		return Magnitude(sample);
	const std::complex<double> turned = sample * std::conj(_loop.Oscillator());
	// Compared with the strength of the last window and not with the sample itself, so that a fading signal, which is
	// mostly noise, hardly moves the loop. Not with the carrier either, which isn't there before the loop is locked.
	_loop.Advance(_strength > 0 ? std::clamp(turned.imag() / _strength, -1.0, 1.0) : 0);

	const std::complex<double> last = _smoothed;
	_smoothed += _smoothingShare * (turned - _smoothed);
	_turnSum += _smoothed * std::conj(last);
	return turned.real();
}

void AmDemodulator::FinishWindow()
{
	// While the loop is locked, nearly all of the signal is real. If it isn't, the loop would take very long to find a
	// carrier that is further away than its bandwidth.
	if (_isSynchronous && _detectedSum < _strengthSum / 2)
		_loop.AddFrequency(std::arg(_turnSum));
	// No modulation changes the average that much, so this is another signal, or none. The slow average would make a
	// loud thump. In sync, noise alone moves the average a little around 0, which mustn't count: compared with the
	// strength, the change is small.
	const double average = _detectedSum / _windowSamples;
	_strength = _strengthSum / _windowSamples;
	const double change = std::abs(average - _carrier);
	if (change > std::max(average, _carrier) / 2 && change > _strength / 4)
	{
		_firstAverage = average;
		_jumpSamplesLeft = _jumpSamples;
	}
	_position = 0;
	_detectedSum = 0;
	_strengthSum = 0;
	_turnSum = 0;
}

} // namespace dsp
