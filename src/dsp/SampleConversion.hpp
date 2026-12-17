// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Block.hpp"

#include <complex>
#include <cstddef>
#include <span>

namespace dsp
{

// Raw samples of any format to cf32, where 1.0 is the full scale of the raw format. samples has to be as long as bytes.
// Exchanging I and Q turns the spectrum around.
void ConvertToFloat(std::span<const std::byte> bytes, SampleFormat format, bool swapIq,
	std::span<std::complex<float>> samples);

} // namespace dsp
