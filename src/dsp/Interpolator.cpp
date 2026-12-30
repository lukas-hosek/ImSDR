// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Interpolator.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
#include <numbers>
#include <type_traits>

namespace dsp
{

using base::Float8;

constexpr double kInterpolatorStopbandDb = 80;
// The nearest one of so many filters is taken. The error is some 50 dB below the signal, which is little beside noise.
constexpr size_t kPlacesBetweenSamples = 256;
// Places are whole numbers of 2^-40 samples
constexpr int kPlaceFractionBits = 40;
constexpr int64_t kWholeSample = int64_t{1} << kPlaceFractionBits;
constexpr int64_t kFilterDistance = kWholeSample / kPlacesBetweenSamples;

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
		const std::complex<float>* const source = &samples[SampleOf(place)];
		const float* const filter = FilterOf(place);
		Float8 sum;
		for (size_t k = 0; k < _length; k += Float8::kComplexSize)
			sum = MultiplyAdd(Float8::Load(source + k), Float8::Load(filter + 2 * k), sum);
		return sum;
	};

	size_t i = 0;
	int64_t place = start;
	while (i < results.size())
	{
		if (isInside(place))
		{
			const size_t samplesLeft = static_cast<size_t>(lastSample) - SampleOf(place) + 1;
			const size_t run = std::min({RunLength(place, distance), samplesLeft, results.size() - i})
				/ Float8::kComplexSize * Float8::kComplexSize;
			if (run > 0)
			{
				ReadRun(&samples[SampleOf(place)], FilterOf(place), results.subspan(i, run));
				i += run;
				place += static_cast<int64_t>(run) * distance;
				continue;
			}
		}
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

size_t Interpolator::SampleOf(int64_t place)
{
	return static_cast<size_t>(place >> kPlaceFractionBits);
}

// Which one is the nearest
size_t Interpolator::FilterIndex(int64_t place)
{
	return static_cast<size_t>(((place & (kWholeSample - 1)) + kFilterDistance / 2) / kFilterDistance);
}

const float* Interpolator::FilterOf(int64_t place) const { return &_filters[2 * FilterIndex(place) * _length]; }

// For how many places from this one on the same filter is the nearest one, with samples that move on by one each time.
// With a step close to 1, these are many.
size_t Interpolator::RunLength(int64_t place, int64_t distance)
{
	const int64_t drift = distance - kWholeSample;
	if (drift == 0)
		return std::numeric_limits<size_t>::max();
	const int64_t fraction = place & (kWholeSample - 1);
	const int64_t middle = static_cast<int64_t>(FilterIndex(place)) * kFilterDistance;
	const int64_t first = std::max<int64_t>(middle - kFilterDistance / 2, 0);
	const int64_t last = std::min(middle + kFilterDistance / 2, kWholeSample) - 1;
	return static_cast<size_t>((drift > 0 ? (last - fraction) / drift : (fraction - first) / -drift) + 1);
}

// The same filter for all results, of which there is a multiple of a vector
void Interpolator::ReadRun(const std::complex<float>* samples, const float* filter,
	std::span<std::complex<float>> results) const
{
	const auto readVectors = [&]<size_t kVectors>(size_t place, std::integral_constant<size_t, kVectors>)
	{
		std::array<Float8, kVectors> sums;
		for (size_t k = 0; k < _length; ++k)
		{
			const Float8 coefficient(filter[2 * k]);
			for (size_t vector = 0; vector < kVectors; ++vector)
			{
				const Float8 values = Float8::Load(samples + place + vector * Float8::kComplexSize + k);
				sums[vector] = MultiplyAdd(values, coefficient, sums[vector]);
			}
		}
		for (size_t vector = 0; vector < kVectors; ++vector)
			sums[vector].Store(&results[place + vector * Float8::kComplexSize]);
	};
	// With fewer vectors at once, the CPU would wait for each addition before it can begin the next one
	constexpr size_t kVectorsAtOnce = 8;
	size_t i = 0;
	for (; i + kVectorsAtOnce * Float8::kComplexSize <= results.size(); i += kVectorsAtOnce * Float8::kComplexSize)
		readVectors(i, std::integral_constant<size_t, kVectorsAtOnce>());
	for (; i < results.size(); i += Float8::kComplexSize)
		readVectors(i, std::integral_constant<size_t, 1>());
}

} // namespace dsp
