// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cmath>
#include <concepts>

namespace base
{

// Of a power: ten times the power is 10 dB more
template <std::floating_point T>
T PowerToDb(T power)
{
	return T(10) * std::log10(power);
}

template <std::floating_point T>
T DbToPower(T db)
{
	return std::pow(T(10), db / T(10));
}

// Of an amplitude: ten times the amplitude is 20 dB more
template <std::floating_point T>
T AmplitudeToDb(T amplitude)
{
	return T(20) * std::log10(amplitude);
}

template <std::floating_point T>
T DbToAmplitude(T db)
{
	return std::pow(T(10), db / T(20));
}

} // namespace base
