// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>

namespace dsp
{

// Moves a signal along the frequency axis
class FrequencyShifter final
{
public:
	explicit FrequencyShifter(double sampleRate);

	// Positive: upwards. The phase goes on without a jump.
	void SetShift(double hz);
	// output may be the same memory as input
	void Process(std::span<const std::complex<float>> input, std::complex<float>* output);

private:
	static constexpr size_t kPieceSamples = 256;

	double _sampleRate;
	// A whole turn is 2^64. So it wraps around by itself, and never loses precision.
	uint64_t _phase = 0; // of the next sample
	uint64_t _step = 0; // from one sample to the next
	std::complex<double> _pieceRotation = 1; // from one piece to the next
	// How far each sample of a piece is turned against the first one. Each part is there twice in a row.
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
};

} // namespace dsp
