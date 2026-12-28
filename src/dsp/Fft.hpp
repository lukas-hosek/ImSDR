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

// The discrete Fourier transform on the CPU, for short ones such as those of audio and of filters. The spectrum's bins
// are in the usual order: 0 Hz first, the negative frequencies in the second half.
class Fft final
{
public:
	explicit Fft(size_t size); // 2ⁿ or 3 · 2ⁿ, with n of at least 4

	size_t Size() const { return _work.Size(); }
	// In place
	void Forward(std::span<std::complex<float>> values);
	// Undoes Forward(), but the values come out multiplied by the size
	void Inverse(std::span<std::complex<float>> values);

private:
	template <bool kIsInverse>
	void Transform(std::span<std::complex<float>> values);
	template <bool kIsInverse>
	void FirstStep(const std::complex<float>* from, std::complex<float>* to) const;
	template <bool kIsInverse>
	const float* Step(const std::complex<float>* from, std::complex<float>* to, size_t size, size_t transformCount,
		const float* turns) const;

	// If the size isn't a power of 4, there is a rest. This step needs no turns.
	template <bool kIsInverse>
	static void LastStep(const std::complex<float>* from, std::complex<float>* to, size_t size, size_t transformCount);

	base::AlignedBuffer<std::complex<float>> _work;
	// For the first step in vectors: the real parts of four turns, each twice, and then the imaginary ones
	base::AlignedBuffer<float> _firstTurns;
	std::vector<float> _turns; // for the other steps: real and imaginary parts, in the order of their use
};

} // namespace dsp
