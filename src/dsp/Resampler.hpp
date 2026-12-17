// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <complex>
#include <span>

namespace dsp
{

// Changes the sample rate by any ratio, which may also change a little on the way
class Resampler final
{
public:
	// Rates and frequencies in Hz. The signal stays intact up to the passband's edge, which is below half of both
	// rates. What would be folded onto it is suppressed by at least 80 dB.
	Resampler(double inputRate, double outputRate, double passband, int maxInputSamples);
	// Suppresses everything from the stopband's edge on. At most the lower rate without the passband, so that nothing
	// is folded onto it.
	Resampler(double inputRate, double outputRate, double passband, double stopband, int maxInputSamples);

	// Multiplies the output rate from the next call on. Near 1: the filter stays the same.
	void SetCorrection(double factor);
	// Returns how many samples it wrote: the average follows the ratio exactly, also across calls
	int Process(std::span<const std::complex<float>> input, std::complex<float>* output);
	// As if there had been silence before
	void Reset();

	// For one call, with corrections of up to 1%
	int MaxOutputSamples() const { return _maxOutputSamples; }

private:
	std::complex<float> Interpolate(double position) const;

	double _step; // from one output sample to the next, in input samples
	double _correctedStep;
	int _maxOutputSamples;

	// The same filter for evenly spaced positions between two input samples, both ends included
	size_t _length;
	base::AlignedBuffer<float> _filters;

	base::AlignedBuffer<std::complex<float>> _samples; // starts with those left over from the call before
	size_t _sampleCount = 0;
	double _position = 0; // of the first input sample that the next output sample needs, and how far it is past it
};

} // namespace dsp
