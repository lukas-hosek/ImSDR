// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <span>

namespace dsp
{

// Weakens the high tones of FM audio as much as the station has amplified them. Both channels, as the real and the
// imaginary part.
class DeEmphasis final
{
public:
	explicit DeEmphasis(double sampleRate) : _sampleRate(sampleRate) {}

	// Of the station's network: 50 µs in Europe. 0 turns the filter off.
	void SetTimeConstant(double seconds);
	void Process(std::span<std::complex<float>> audio);

private:
	double _sampleRate;
	double _timeConstant = 0;
	// output = inputGain * input + lastInputGain * last input + lastOutputGain * last output
	float _inputGain = 1;
	float _lastInputGain = 0;
	float _lastOutputGain = 0;
	std::complex<float> _lastInput;
	std::complex<float> _lastOutput;
};

} // namespace dsp
