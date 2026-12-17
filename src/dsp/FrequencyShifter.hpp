// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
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
	uint64_t _step = 0;  // from one sample to the next
	// How far each sample of a piece is turned against the first one. Only that one is calculated anew for each piece,
	// in double precision, so errors don't add up.
	std::array<std::complex<float>, kPieceSamples> _rotations;
};

} // namespace dsp
