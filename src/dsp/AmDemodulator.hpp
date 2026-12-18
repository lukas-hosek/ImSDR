// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/PhaseLockedLoop.hpp"

#include <complex>
#include <span>

namespace dsp
{

// Turns the strength of a signal into audio
class AmDemodulator final
{
public:
	explicit AmDemodulator(double sampleRate);

	// Multiplies the signal with a carrier of its own, which follows the station's. It goes on when that fades for a
	// moment, where the envelope would be distorted.
	void SetSynchronous(bool isSynchronous);
	// audio: without the carrier. levels: the strength of the carrier at each sample, for an AutomaticGain.
	void Process(std::span<const std::complex<float>> samples, float* audio, float* levels);
	// For another signal
	void Reset();

private:
	double Detect(std::complex<double> sample);
	void FinishWindow();

	// The carrier is the average of the signal, and a station can appear or disappear at any time
	double _averageShare; // of a new sample
	int _windowSamples;
	double _jumpShare;
	int _jumpSamples;
	bool _isSynchronous = false;
	double _firstAverage = 0;
	double _carrier = 0;
	int _jumpSamplesLeft = 0;
	double _strength = 0; // the average magnitude of the last window

	PhaseLockedLoop _loop;
	double _smoothingShare;
	std::complex<double> _smoothed; // the signal close to the frequency of the loop

	// In the current window
	int _position = 0;
	double _detectedSum = 0;
	double _strengthSum = 0;
	std::complex<double> _turnSum; // its angle is how far _smoothed turns from one sample to the next
};

} // namespace dsp
