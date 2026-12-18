// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Block.hpp"

#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>

namespace dsp
{

// Raw samples of any format to cf32, where 1.0 is the full scale of the raw format. samples has to be as long as bytes.
// Exchanging I and Q turns the spectrum around.
void ConvertToFloat(std::span<const std::byte> bytes, SampleFormat format, bool swapIq,
	std::span<std::complex<float>> samples);

// cf32 to ci16 for a file, where 1.0 becomes fullScale. Rounds to the nearest integer, and what doesn't fit gets the
// highest or lowest value. components holds I and Q of each sample, so it is twice as long as samples.
void ConvertToCi16(std::span<const std::complex<float>> samples, float fullScale, std::span<int16_t> components);

// Exchanges I and Q of samples in any format, which turns a mirrored spectrum upright and loses nothing. bytes and
// swapped are as long as each other, and may not overlap.
void SwapIq(std::span<const std::byte> bytes, SampleFormat format, std::span<std::byte> swapped);

} // namespace dsp
