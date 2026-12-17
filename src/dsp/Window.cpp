// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Window.hpp"

#include <cmath>
#include <numbers>
#include <span>

namespace dsp
{

// The windows are sums of cosines with alternating signs. These are the factors.
constexpr double kHannFactors[] = {0.5, 0.5};
constexpr double kBlackmanHarrisFactors[] = {0.35875, 0.48829, 0.14128, 0.01168};
constexpr double kFlatTopFactors[] = {0.21557895, 0.41663158, 0.277263158, 0.083578947, 0.006947368};

static std::span<const double> WindowFactors(WindowFunction function)
{
	switch (function)
	{
	case WindowFunction::Hann:
		return kHannFactors;
	case WindowFunction::BlackmanHarris:
		return kBlackmanHarrisFactors;
	case WindowFunction::FlatTop:
		return kFlatTopFactors;
	}
	return kBlackmanHarrisFactors;
}

std::vector<float> MakeWindow(WindowFunction function, int length)
{
	const std::span<const double> factors = WindowFactors(function);
	std::vector<float> window(static_cast<size_t>(length));
	for (int index = 0; index < length; ++index)
	{
		const double angle = 2 * std::numbers::pi * index / length;
		double value = 0;
		double sign = 1;
		for (size_t term = 0; term < factors.size(); ++term)
		{
			value += sign * factors[term] * std::cos(static_cast<double>(term) * angle);
			sign = -sign;
		}
		window[static_cast<size_t>(index)] = static_cast<float>(value);
	}
	return window;
}

} // namespace dsp
