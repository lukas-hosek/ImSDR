// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cmath>
#include <complex>

namespace dsp
{

// The same as std::abs, but many times faster, as it doesn't look for squares that are too large or small for the type:
// signals are far from both
template <class T>
T Magnitude(std::complex<T> value)
{
	return std::sqrt(value.real() * value.real() + value.imag() * value.imag());
}

} // namespace dsp
