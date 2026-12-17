// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>

namespace dsp
{

// An oscillator that follows the phase of a carrier
class PhaseLockedLoop final
{
public:
	// The wider its bandwidth, the faster it follows, and the more noise gets through
	PhaseLockedLoop(double sampleRate, double bandwidth);

	// The carrier divided by this is real while the loop is locked
	std::complex<double> Oscillator() const { return std::polar(1.0, _phase); }
	// To the next sample. phaseError: how far the carrier is ahead of the oscillator, in radians.
	void Advance(double phaseError);
	// Moves the oscillator's frequency, in radians for each sample
	void AddFrequency(double step) { _frequency += step; }
	double Frequency() const { return _frequency; }
	void Reset();

private:
	double _phaseGain;
	double _frequencyGain;
	double _phase = 0; // radians
	double _frequency = 0; // radians for each sample
};

} // namespace dsp
