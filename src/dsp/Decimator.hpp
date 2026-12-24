// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/DecimationFilter.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/HalfbandDecimator.hpp"

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace dsp
{

// Divides the sample rate by a power of two, and moves a band to 0 Hz on the way
class Decimator final
{
public:
	// passband: how far the band reaches to each side of its centre, in Hz, at most 45% of the new rate. It stays
	// intact, and what would be folded onto it is suppressed by at least 78 dB.
	Decimator(double inputRate, int factor, double passband);

	// Moves the signal upwards, or downwards if it is negative, in Hz
	void SetShift(double hz);
	// Returns how many samples it wrote to output, which can't be the memory of the input: one for as many samples as
	// the factor, also across calls
	int Process(std::span<const std::complex<float>> input, std::complex<float>* output);
	void Reset(); // as if there had been silence before

private:
	// Short enough for the fast caches, however long the blocks are
	static constexpr int kPieceSamples = 4096;

	int ProcessPiece(std::span<const std::complex<float>> input, std::complex<float>* output);

	double _inputRate;
	// First those that divide by the most, as long as they are short
	std::vector<DecimationFilter> _filters;
	// After the first filter, which already takes its samples from around the band
	FrequencyShifter _shifter;
	bool _isShifted = false;
	std::vector<HalfbandDecimator> _halfbands;
	base::AlignedBuffer<std::complex<float>> _piece;
};

} // namespace dsp
