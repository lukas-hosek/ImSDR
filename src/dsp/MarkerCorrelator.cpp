// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/MarkerCorrelator.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <numbers>

namespace dsp
{

// Of the table of likelihoods. In a signal with an average power of 1, only a short burst has a higher correlation.
constexpr float kMostCorrelation = 16;
constexpr float kStepsPerUnit = 256; // lines between them are exact to 5e-5

// The logarithm of the modified Bessel function of the first kind and of order 0
static double LogBesselI0(double x)
{
	if (x < 20)
	{
		double sum = 1;
		double term = 1;
		for (int k = 1; term > sum * 1e-17; ++k)
		{
			const double factor = x / (2 * k);
			term *= factor * factor;
			sum += term;
		}
		return std::log(sum);
	}
	// Its series for large numbers
	double sum = 1;
	double term = 1;
	for (int k = 1; k <= 8; ++k)
	{
		term *= (2 * k - 1) * (2 * k - 1) / (8 * x * k);
		sum += term;
	}
	return x - std::log(2 * std::numbers::pi * x) / 2 + std::log(sum);
}

// In noise of the power 1, a marker of this level has a correlation with the distribution of Rice, and other data one
// with that of Rayleigh. The logarithm of their ratio is ln I0(2 * level * correlation) - level^2.
MarkerCorrelator::MarkerCorrelator(std::span<const Pattern> patterns, float level)
	: _likelihoods(static_cast<size_t>(kMostCorrelation * kStepsPerUnit) + 2)
{
	for (const Pattern& pattern : patterns)
	{
		Symbols& symbols = _patterns.emplace_back();
		float power = 0;
		for (size_t i = 0; i < pattern.size(); ++i)
		{
			if (pattern[i] == std::complex<float>())
				continue;
			symbols.known.push_back({i * kSamplesPerSymbol, pattern[i].real(), pattern[i].imag()});
			power += std::norm(pattern[i]);
		}
		symbols.samples = symbols.known.back().offset + 1;
		symbols.scale = 1 / std::sqrt(power);
	}
	for (size_t i = 0; i < _likelihoods.size(); ++i)
	{
		const double correlation = static_cast<double>(i) / kStepsPerUnit;
		_likelihoods[i] = static_cast<float>(LogBesselI0(2 * level * correlation) - level * level);
	}
}

void MarkerCorrelator::Score(std::span<const std::complex<float>> samples, size_t pattern,
	std::span<float> scores) const
{
	using base::Float8;
	assert(scores.size() == samples.size());
	const Symbols& symbols = _patterns[pattern];
	// Two vectors of scores, from four of samples: with less at once, the CPU would wait for each addition
	constexpr size_t kPlacesAtOnce = 2 * Float8::kSize;
	const Float8 toSteps(symbols.scale * kStepsPerUnit);
	const Float8 mostSteps(kMostCorrelation * kStepsPerUnit);
	const auto score = [&](const std::complex<float>* first, float* result)
	{
		std::array<Float8, 4> reals;
		std::array<Float8, 4> imaginaries;
		for (const Symbol& symbol : symbols.known)
		{
			const Float8 real(symbol.real);
			const Float8 imaginary(symbol.imaginary);
			for (size_t i = 0; i < reals.size(); ++i)
			{
				const Float8 values = Float8::Load(first + symbol.offset + i * Float8::kComplexSize);
				reals[i] = MultiplyAdd(values, real, reals[i]);
				imaginaries[i] = MultiplyAdd(values, imaginary, imaginaries[i]);
			}
		}
		for (size_t i = 0; i < reals.size(); i += 2)
		{
			const Float8 powers = ComplexPowers(SubtractTimesI(reals[i], imaginaries[i]),
				SubtractTimesI(reals[i + 1], imaginaries[i + 1]));
			const Float8 steps = Min(Sqrt(powers) * toSteps, mostSteps);
			LookUpBetween(_likelihoods.data(), steps).Store(result + i / 2 * Float8::kSize);
		}
	};

	const size_t places = samples.size() - std::min(samples.size(), symbols.samples - 1);
	size_t i = 0;
	for (; i + symbols.samples - 1 + kPlacesAtOnce <= samples.size(); i += kPlacesAtOnce)
		score(&samples[i], &scores[i]);
	for (; i < places; ++i)
	{
		const float correlation = std::sqrt(Power(samples, symbols, i));
		std::array<float, Float8::kSize> result;
		LookUpBetween(_likelihoods.data(), Min(Float8(correlation * kStepsPerUnit), mostSteps)).Store(result.data());
		scores[i] = result[0];
	}
	// The pattern would go on beyond the end
	std::fill(scores.begin() + static_cast<ptrdiff_t>(places), scores.end(), _likelihoods.front());
}

float MarkerCorrelator::Power(std::span<const std::complex<float>> samples, const Symbols& symbols, size_t place) const
{
	if (place + symbols.samples > samples.size())
		return 0;
	std::complex<float> sum;
	for (const Symbol& symbol : symbols.known)
		sum += samples[place + symbol.offset] * std::complex<float>(symbol.real, -symbol.imaginary);
	return std::norm(sum) * symbols.scale * symbols.scale;
}

// By a parabola through the powers there and beside it
double MarkerCorrelator::FindOffset(std::span<const std::complex<float>> samples, size_t pattern, size_t place) const
{
	assert(place > 0);
	const Symbols& symbols = _patterns[pattern];
	const double before = Power(samples, symbols, place - 1);
	const double there = Power(samples, symbols, place);
	const double after = Power(samples, symbols, place + 1);
	const double curve = std::min(before - 2 * there + after, -1e-9);
	return std::clamp((before - after) / 2 / curve, -1.0, 1.0);
}

} // namespace dsp
