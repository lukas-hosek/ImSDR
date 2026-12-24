// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace dsp
{

// Divides the sample rate in one step, for a band that is narrow against the new rate. Signals next to the band stay,
// and are folded onto each other, for a later filter to remove.
class DecimationFilter final
{
public:
	// The factor is 2, 4 or 8. passband: how far the band reaches to each side of its centre, as a part of the input's sample rate. What would be
	// folded onto it is suppressed by at least 84 dB.
	DecimationFilter(int factor, double passband, int maxInputSamples);

	// Where the band is: this far below 0 Hz, as a part of the input's sample rate. The results have to be shifted
	// upwards by as much to get it to 0 Hz.
	void SetShift(double shift);
	// Returns the results, one for as many samples as the factor, also across calls. They stay until the next call.
	std::span<std::complex<float>> Process(std::span<const std::complex<float>> input);
	void Reset(); // as if there had been silence before

private:
	void TurnResponse();
	void Calculate(const std::complex<float>* samples, size_t count, std::complex<float>* results) const;
	template <size_t kFactor>
	void CalculateBy(const std::complex<float>* samples, size_t count, std::complex<float>* results) const;
	template <size_t kDistance>
	void CalculateFour(const std::complex<float>* samples, std::complex<float>* results) const;
	template <size_t kDistance>
	void CalculateFourShifted(const std::complex<float>* samples, std::complex<float>* results) const;

	size_t _factor;
	std::vector<double> _response; // around 0 Hz. Its length is a multiple of a vector's.
	// The response around the band, a vector of four real parts, each twice, and then one of the imaginary parts
	base::AlignedBuffer<float> _coefficients;
	double _shift = 0;
	base::AlignedBuffer<std::complex<float>> _joint; // the samples left over from the call before, and the next ones
	size_t _leftOver = 0;
	base::AlignedBuffer<std::complex<float>> _results;
};

} // namespace dsp
