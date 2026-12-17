// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <span>

namespace dsp
{

// Turns audio on and off without a click
class Fader final
{
public:
	explicit Fader(double sampleRate);

	// Left and right as the real and imaginary parts
	void Process(std::span<std::complex<float>> audio, bool isOn);
	bool IsSilent() const { return _gain == 0; }

private:
	float _step; // of the gain from one sample to the next
	float _gain = 0;
};

} // namespace dsp
