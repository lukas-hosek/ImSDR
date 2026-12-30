// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/CacheLine.hpp"
#include "base/Simd.hpp"

#include <complex>
#include <cstdint>
#include <span>

namespace dsp
{

// Changes the sample rate by any ratio, which may also change a little on the way
class Resampler final
{
public:
	static constexpr double kUsualSuppression = 86;

	// Rates and frequencies in Hz. The signal stays intact up to the passband's edge, which is below half of both
	// rates. What would be folded onto it is suppressed by at least 80 dB.
	Resampler(double inputRate, double outputRate, double passband, int maxInputSamples);
	// Suppresses everything from the stopband's edge on. At most the lower rate without the passband, so that nothing
	// is folded onto it. suppression: in dB. With less than usual, the filter is shorter.
	Resampler(double inputRate, double outputRate, double passband, double stopband, int maxInputSamples,
		double suppression = kUsualSuppression);

	// Multiplies the output rate from the next call on. Near 1: the filter stays the same.
	void SetCorrection(double factor);
	// Returns how many samples it wrote: the average follows the ratio exactly, also across calls
	int Process(std::span<const std::complex<float>> input, std::complex<float>* output);
	// As if there had been silence before
	void Reset();

	// For one call, with corrections of up to 1%
	int MaxOutputSamples() const { return _maxOutputSamples; }

private:
	static uint64_t ToPosition(double samples);
	void Append(std::span<const std::complex<float>> input);
	int InterpolateAll(std::complex<float>* output);
	base::Float8 Interpolate(uint64_t position) const;

	double _exactStep; // from one output sample to the next, in input samples
	uint64_t _step; // the same with the correction. Positions are whole numbers of 2^-44 samples.
	int _maxOutputSamples;

	// The same filter for evenly spaced positions between two input samples. After each vector of coefficients comes
	// one with their differences to the next filter.
	size_t _length;
	base::AlignedBuffer<float> _filters;

	// The real parts of the samples and, from _maxSamples on, the imaginary ones. Both start with those left over from
	// the samples before. Unless the filter is very long, all of it is in one page.
	size_t _maxSamples;
	base::AlignedBuffer<float, base::kPageSize> _samples;
	size_t _sampleCount = 0;
	uint64_t _position = 0; // of the first input sample that the next output sample needs, and how far it is past it
};

} // namespace dsp
