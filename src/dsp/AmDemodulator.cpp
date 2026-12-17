// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/AmDemodulator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr double kCarrierAverageCutoff = 5; // Hz, far enough below the lowest tones
constexpr double kCarrierWindow = 0.02; // seconds
constexpr double kCarrierLoopBandwidth = 30; // Hz
constexpr double kCarrierSearchBandwidth = 500; // Hz

static double ToShare(double cutoff, double sampleRate)
{
	return 1 - std::exp(-2 * std::numbers::pi * cutoff / sampleRate);
}

AmDemodulator::AmDemodulator(double sampleRate)
	: _averageShare(ToShare(kCarrierAverageCutoff, sampleRate)),
	  _windowSamples(static_cast<int>(kCarrierWindow * sampleRate)), _loop(sampleRate, kCarrierLoopBandwidth),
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
		_carrier += _averageShare * (_firstAverage - _carrier);
		audio[i] = static_cast<float>(detected - _carrier);
		// Full modulation doubles the signal. It is stronger than that only while the average hasn't caught up.
		levels[i] = static_cast<float>(std::max(_carrier, std::abs(detected) / 2));

		_detectedSum += detected;
		_strengthSum += std::abs(samples[i]);
		if (++_position == _windowSamples)
			FinishWindow();
	}
}

double AmDemodulator::Detect(std::complex<double> sample)
{
	if (!_isSynchronous)
		return std::abs(sample);
	const std::complex<double> turned = sample * std::conj(_loop.Oscillator());
	// Compared with the carrier and not with the sample itself, so that a fading signal, which is mostly noise, hardly
	// moves the loop
	_loop.Advance(_carrier > 0 ? std::clamp(turned.imag() / _carrier, -1.0, 1.0) : 0);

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
	// No modulation changes the average that much, so this is another signal. The slow average would make a loud thump.
	const double average = _strengthSum / _windowSamples;
	if (average > 2 * _carrier || average < _carrier / 2)
	{
		_firstAverage = average;
		_carrier = average;
	}
	_position = 0;
	_detectedSum = 0;
	_strengthSum = 0;
	_turnSum = 0;
}

} // namespace dsp
