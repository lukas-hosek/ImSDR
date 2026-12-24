// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/CacheLine.hpp"
#include "dsp/FastConvolver.hpp"

#include <complex>
#include <cstddef>
#include <optional>
#include <span>

namespace dsp
{

// Weighs each sample and those before it with a fixed set of coefficients, which may also be complex
class FirFilter final
{
public:
	explicit FirFilter(size_t length);

	size_t Length() const { return _length; }
	// From the coefficient of the newest sample to that of the oldest one. All are zero at first.
	void SetCoefficients(std::span<const std::complex<float>> coefficients);
	// In place
	void Process(std::span<std::complex<float>> samples);
	void Reset(); // as if there had been silence before

private:
	void ProcessPiece(std::span<std::complex<float>> samples);
	void Calculate(const std::complex<float>* samples, std::complex<float>* results) const;
	void CalculateSymmetric(const std::complex<float>* samples, std::complex<float>* results) const;

	size_t _length;
	std::optional<FastConvolver> _convolver; // does everything if the filter is long
	// Of the oldest sample first, because the samples are in that order
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	bool _isSymmetric = false; // and real, with a coefficient in the middle
	// Starts with those from the piece before
	base::AlignedBuffer<std::complex<float>, base::kPageSize> _samples;
};

} // namespace dsp
