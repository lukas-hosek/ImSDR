// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Resampler.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace dsp
{

// Between them, the coefficients are interpolated. The error of that is below -85 dB.
constexpr int kFilterBits = 7;
constexpr int kFilterCount = 1 << kFilterBits;
// Of a position, for the part between two samples
constexpr int kFractionBits = 44;
constexpr double kResamplerStopbandDb = 86;
constexpr double kMaxCorrection = 0.01;

Resampler::Resampler(double inputRate, double outputRate, double passband, int maxInputSamples)
	: Resampler(inputRate, outputRate, passband, std::min(inputRate, outputRate) - passband, maxInputSamples)
{
}

Resampler::Resampler(double inputRate, double outputRate, double passband, double stopband, int maxInputSamples)
	: _exactStep(inputRate / outputRate), _step(ToPosition(_exactStep)),
	  _maxOutputSamples(static_cast<int>(std::ceil(maxInputSamples / _exactStep * (1 + kMaxCorrection))) + 1)
{
	assert(passband < stopband && stopband <= std::min(inputRate, outputRate) - passband);
	const double cutoff = (passband + stopband) / 2 / inputRate;
	const size_t length = static_cast<size_t>(KaiserLength(kResamplerStopbandDb, (stopband - passband) / inputRate));
	_length = (length + base::Float8::kSize - 1) / base::Float8::kSize * base::Float8::kSize;

	_filters.Reset(2 * kFilterCount * _length);
	const double reach = static_cast<double>(_length) / 2;
	std::vector<float> filter(_length);
	std::vector<double> exact(_length);
	for (size_t i = 0; i <= kFilterCount; ++i)
	{
		double sum = 0;
		for (size_t k = 0; k < _length; ++k)
		{
			const double distance = static_cast<double>(k) - (reach - 1) - static_cast<double>(i) / kFilterCount;
			const double angle = 2 * std::numbers::pi * cutoff * distance;
			const double ideal = angle == 0 ? 1 : std::sin(angle) / angle;
			exact[k] = ideal * KaiserWindow(distance / reach, kResamplerStopbandDb);
			sum += exact[k];
		}
		for (size_t k = 0; k < _length; ++k)
		{
			// A constant signal has to keep its level at every position
			const float coefficient = static_cast<float>(exact[k] / sum);
			const float before = std::exchange(filter[k], coefficient);
			const size_t place = 2 * k - k % base::Float8::kSize; // among the coefficients and differences
			if (i < kFilterCount)
				_filters[2 * i * _length + place] = coefficient;
			if (i > 0)
				_filters[2 * (i - 1) * _length + place + base::Float8::kSize] = coefficient - before;
		}
	}
	_maxSamples = std::max(base::kPageSize / sizeof(float) / 2, std::bit_ceil(2 * _length));
	assert(_maxSamples < size_t{1} << (63 - kFractionBits));
	_samples.Reset(2 * _maxSamples);
	Reset();
}

uint64_t Resampler::ToPosition(double samples)
{
	return static_cast<uint64_t>(std::llround(std::ldexp(samples, kFractionBits)));
}

void Resampler::SetCorrection(double factor)
{
	assert(std::abs(factor - 1) <= kMaxCorrection);
	_step = ToPosition(_exactStep / factor);
}

void Resampler::Reset()
{
	// The first output sample comes with the first input sample
	_sampleCount = _length - 1;
	_samples.Clear();
	_position = 0;
}

// The output sample still has to be added up: in each half, the first two are parts of the real part, and the others of
// the imaginary one. Inline, as calls would take a fifth of the time.
inline base::Float8 Resampler::Interpolate(uint64_t position) const
{
	const size_t filterIndex = position >> (kFractionBits - kFilterBits) & (kFilterCount - 1);
	// As many bits of the rest as a float can hold
	constexpr int kWeightBits = 23;
	const auto rest =
		static_cast<int32_t>(position >> (kFractionBits - kFilterBits - kWeightBits) & ((1 << kWeightBits) - 1));
	const base::Float8 weight(static_cast<float>(rest) * (1.0f / (1 << kWeightBits)));
	const float* const filter = &_filters[2 * filterIndex * _length];
	const float* const real = &_samples[position >> kFractionBits];
	const float* const imaginary = real + _maxSamples;
	const auto coefficients = [filter, weight](size_t k)
	{
		return MultiplyAdd(weight, base::Float8::Load(filter + 2 * k + base::Float8::kSize),
			base::Float8::Load(filter + 2 * k));
	};
	// Two sums each, so that the CPU can begin an addition before the last one is done
	base::Float8 realSum, otherRealSum, imaginarySum, otherImaginarySum;
	size_t k = 0;
	for (; k + 2 * base::Float8::kSize <= _length; k += 2 * base::Float8::kSize)
	{
		const size_t other = k + base::Float8::kSize;
		const base::Float8 own = coefficients(k);
		const base::Float8 others = coefficients(other);
		realSum = MultiplyAdd(own, base::Float8::Load(real + k), realSum);
		imaginarySum = MultiplyAdd(own, base::Float8::Load(imaginary + k), imaginarySum);
		otherRealSum = MultiplyAdd(others, base::Float8::Load(real + other), otherRealSum);
		otherImaginarySum = MultiplyAdd(others, base::Float8::Load(imaginary + other), otherImaginarySum);
	}
	if (k < _length)
	{
		const base::Float8 own = coefficients(k);
		realSum = MultiplyAdd(own, base::Float8::Load(real + k), realSum);
		imaginarySum = MultiplyAdd(own, base::Float8::Load(imaginary + k), imaginarySum);
	}
	return AddNeighbours(realSum + otherRealSum, imaginarySum + otherImaginarySum);
}

void Resampler::Append(std::span<const std::complex<float>> input)
{
	assert(_sampleCount + input.size() <= _maxSamples);
	float* const real = _samples.Data() + _sampleCount;
	float* const imaginary = real + _maxSamples;
	size_t i = 0;
	for (; i + base::Float8::kSize <= input.size(); i += base::Float8::kSize)
	{
		const auto [reals, imaginaries] = SplitRealImaginary(base::Float8::Load(&input[i]),
			base::Float8::Load(&input[i + base::Float8::kComplexSize]));
		reals.Store(real + i);
		imaginaries.Store(imaginary + i);
	}
	for (; i < input.size(); ++i)
	{
		real[i] = input[i].real();
		imaginary[i] = input[i].imag();
	}
	_sampleCount += input.size();
}

int Resampler::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	int count = 0;
	while (!input.empty())
	{
		const size_t appended = std::min(input.size(), _maxSamples - _sampleCount);
		Append(input.first(appended));
		count += InterpolateAll(output + count);
		input = input.subspan(appended);
	}
	return count;
}

int Resampler::InterpolateAll(std::complex<float>* output)
{
	const uint64_t end = static_cast<uint64_t>(_sampleCount + 1 - std::min(_sampleCount + 1, _length))
		<< kFractionBits;
	const uint64_t step = _step;
	uint64_t position = _position;
	int count = 0;
	// Adding up is a large part of the work, and takes no longer for four
	for (; position + 3 * step < end; position += 4 * step, count += 4)
	{
		const base::Float8 a = Interpolate(position);
		const base::Float8 b = Interpolate(position + step);
		const base::Float8 c = Interpolate(position + 2 * step);
		const base::Float8 d = Interpolate(position + 3 * step);
		AddHalves(AddNeighbours(a, b), AddNeighbours(c, d)).Store(output + count);
	}
	for (; position < end; position += step, ++count)
		output[count] = AddNeighbours(Interpolate(position), base::Float8()).ComplexSum();

	// With a large step, the next output sample may need only samples that aren't there yet
	const size_t used = std::min(static_cast<size_t>(position >> kFractionBits), _sampleCount);
	float* const real = _samples.Data();
	float* const imaginary = real + _maxSamples;
	std::copy(real + used, real + _sampleCount, real);
	std::copy(imaginary + used, imaginary + _sampleCount, imaginary);
	_sampleCount -= used;
	_position = position - (static_cast<uint64_t>(used) << kFractionBits);
	return count;
}

} // namespace dsp
