// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Fft.hpp"

#include <bit>
#include <cassert>
#include <numbers>

namespace dsp
{

Fft::Fft(size_t size) : _turns(size / 2), _reversed(size)
{
	assert(std::has_single_bit(size));
	for (size_t k = 0; k < _turns.size(); ++k)
	{
		const double angle = -2 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(size);
		_turns[k] = std::complex<float>(std::polar(1.0, angle));
	}
	const int bits = std::countr_zero(size);
	for (size_t i = 0; i < size; ++i)
	{
		uint32_t reversed = 0;
		for (int bit = 0; bit < bits; ++bit)
			reversed |= static_cast<uint32_t>((i >> bit) & 1) << (bits - 1 - bit);
		_reversed[i] = reversed;
	}
}

void Fft::Forward(std::span<std::complex<float>> values) const { Transform(values, false); }

void Fft::Inverse(std::span<std::complex<float>> values) const
{
	Transform(values, true);
	const float scale = 1.0f / static_cast<float>(values.size());
	for (std::complex<float>& value : values)
		value *= scale;
}

// Radix 2, decimation in time
void Fft::Transform(std::span<std::complex<float>> values, bool isInverse) const
{
	assert(values.size() == Size());
	for (size_t i = 0; i < values.size(); ++i)
	{
		if (i < _reversed[i])
			std::swap(values[i], values[_reversed[i]]);
	}
	for (size_t half = 1; half < values.size(); half *= 2)
	{
		const size_t turnStep = values.size() / (2 * half);
		for (size_t start = 0; start < values.size(); start += 2 * half)
		{
			for (size_t k = 0; k < half; ++k)
			{
				const std::complex<float> turn = _turns[k * turnStep];
				const float turnImaginary = isInverse ? -turn.imag() : turn.imag();
				std::complex<float>& even = values[start + k];
				std::complex<float>& odd = values[start + k + half];
				// Written out, as std::complex checks for infinities on the way
				const std::complex<float> turned(odd.real() * turn.real() - odd.imag() * turnImaginary,
					odd.real() * turnImaginary + odd.imag() * turn.real());
				odd = even - turned;
				even += turned;
			}
		}
	}
}

} // namespace dsp
