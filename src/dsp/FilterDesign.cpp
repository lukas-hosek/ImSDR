// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/FilterDesign.hpp"

#include <cmath>
#include <numbers>

namespace dsp
{

int KaiserLength(double stopbandDb, double transition)
{
	return static_cast<int>(std::ceil((stopbandDb - 7.95) / (2.285 * 2 * std::numbers::pi * transition))) + 1;
}

// The modified Bessel function of the first kind and of order 0. std::cyl_bessel_i would do, but it sets a global
// variable, so two threads can't use it at once.
static double BesselI0(double x)
{
	double sum = 1;
	double term = 1;
	for (int k = 1; term > sum * 1e-17; ++k)
	{
		const double factor = x / (2 * k);
		term *= factor * factor;
		sum += term;
	}
	return sum;
}

double KaiserWindow(double position, double stopbandDb)
{
	// Kaiser's formula for more than 50 dB
	const double beta = 0.1102 * (stopbandDb - 8.7);
	return BesselI0(beta * std::sqrt(1 - position * position)) / BesselI0(beta);
}

std::vector<float> DesignHalfband(double passband, double stopbandDb)
{
	// The stopband mirrors the passband around a quarter of the sample rate
	const int length = KaiserLength(stopbandDb, 0.5 - 2 * passband);
	const int count = (length + 1) / 4 + 1;
	const double reach = 2 * count; // the window is zero at the next coefficient that isn't used

	std::vector<double> coefficients;
	double sum = 0;
	for (int i = 0; i < count; ++i)
	{
		const double distance = 2 * i + 1;
		const double ideal = std::sin(std::numbers::pi * distance / 2) / (std::numbers::pi * distance);
		coefficients.push_back(ideal * KaiserWindow(distance / reach, stopbandDb));
		sum += coefficients.back();
	}
	// A constant signal has to keep its level exactly
	std::vector<float> result;
	for (const double coefficient : coefficients)
		result.push_back(static_cast<float>(coefficient * 0.25 / sum));
	return result;
}

} // namespace dsp
