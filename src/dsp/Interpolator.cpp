// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Interpolator.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace dsp
{

using base::Float8;

constexpr double kInterpolatorStopbandDb = 80;
// The nearest one of so many filters is taken. The error is some 50 dB below the signal, which is little beside noise.
constexpr int kPlacesBits = 8;
constexpr size_t kPlacesBetweenSamples = size_t{1} << kPlacesBits;
// Places are whole numbers of 2^-40 samples
constexpr int kPlaceFractionBits = 40;

Interpolator::Interpolator(size_t length) : _length(length), _filters(2 * length * (kPlacesBetweenSamples + 1))
{
	assert(length > 0 && length % Float8::kComplexSize == 0);
	const double reach = static_cast<double>(_length) / 2;
	for (size_t place = 0; place <= kPlacesBetweenSamples; ++place)
	{
		for (size_t k = 0; k < _length; ++k)
		{
			const double fraction = static_cast<double>(place) / static_cast<double>(kPlacesBetweenSamples);
			const double distance = static_cast<double>(k) - (reach - 1) - fraction;
			const double angle = std::numbers::pi * distance;
			const double ideal = angle == 0 ? 1 : std::sin(angle) / angle;
			const double coefficient = ideal * KaiserWindow(distance / reach, kInterpolatorStopbandDb);
			std::fill_n(&_filters[2 * (place * _length + k)], 2, static_cast<float>(coefficient));
		}
	}
}

void Interpolator::Read(std::span<const std::complex<float>> samples, double first, double step,
	std::span<std::complex<float>> results) const
{
	const auto toPlace = [](double value) { return std::llround(std::ldexp(value, kPlaceFractionBits)); };
	const int64_t start = toPlace(first) - (static_cast<int64_t>(_length / 2 - 1) << kPlaceFractionBits);
	const int64_t distance = toPlace(step);
	const int64_t lastSample = std::ssize(samples) - static_cast<int64_t>(_length);
	const auto isInside = [lastSample](int64_t place)
	{
		return place >= 0 && place >> kPlaceFractionBits <= lastSample;
	};
	const auto read = [&](int64_t place)
	{
		constexpr int64_t kHalfPlace = int64_t{1} << (kPlaceFractionBits - kPlacesBits - 1);
		constexpr int64_t kFraction = (int64_t{1} << kPlaceFractionBits) - 1;
		const std::complex<float>* const source = &samples[static_cast<size_t>(place >> kPlaceFractionBits)];
		const int64_t nearest = ((place & kFraction) + kHalfPlace) >> (kPlaceFractionBits - kPlacesBits);
		const float* const filter = &_filters[2 * static_cast<size_t>(nearest) * _length];
		Float8 sum;
		for (size_t k = 0; k < _length; k += Float8::kComplexSize)
			sum = MultiplyAdd(Float8::Load(source + k), Float8::Load(filter + 2 * k), sum);
		return sum;
	};

	size_t i = 0;
	int64_t place = start;
	while (i < results.size())
	{
		if (i + Float8::kComplexSize <= results.size() && isInside(place) && isInside(place + 3 * distance))
		{
			ComplexSums(read(place), read(place + distance), read(place + 2 * distance), read(place + 3 * distance))
				.Store(&results[i]);
			i += Float8::kComplexSize;
			place += static_cast<int64_t>(Float8::kComplexSize) * distance;
			continue;
		}
		results[i] = isInside(place) ? read(place).ComplexSum() : std::complex<float>();
		++i;
		place += distance;
	}
}

} // namespace dsp
