// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <cstdint>
#include <span>
#include <vector>

namespace dsp
{

// The discrete Fourier transform on the CPU, for short ones such as those of audio. The spectrum's bins are in the
// usual order: 0 Hz first, the negative frequencies in the second half.
class Fft final
{
public:
	explicit Fft(size_t size); // a power of two

	size_t Size() const { return _reversed.size(); }
	// In place
	void Forward(std::span<std::complex<float>> values) const;
	// With the division by the size, so that it undoes Forward()
	void Inverse(std::span<std::complex<float>> values) const;

private:
	void Transform(std::span<std::complex<float>> values, bool isInverse) const;

	std::vector<std::complex<float>> _turns; // e^(-2 pi i k / size) for k up to half the size
	std::vector<uint32_t> _reversed; // where each value goes first: its index with the bits in reverse order
};

} // namespace dsp
