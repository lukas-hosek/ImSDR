// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Resampler.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr size_t kComplexPerVector = base::Float8::kSize / 2;
// Between them, the coefficients are interpolated. The error of that is below -85 dB.
constexpr int kFilterCount = 128;
constexpr double kResamplerStopbandDb = 86;
constexpr double kMaxCorrection = 0.01;

Resampler::Resampler(double inputRate, double outputRate, double passband, int maxInputSamples)
	: Resampler(inputRate, outputRate, passband, std::min(inputRate, outputRate) - passband, maxInputSamples)
{
}

Resampler::Resampler(double inputRate, double outputRate, double passband, double stopband, int maxInputSamples)
	: _step(inputRate / outputRate), _correctedStep(_step),
	  _maxOutputSamples(static_cast<int>(std::ceil(maxInputSamples / _step * (1 + kMaxCorrection))) + 1)
{
	assert(passband < stopband && stopband <= std::min(inputRate, outputRate) - passband);
	const double cutoff = (passband + stopband) / 2 / inputRate;
	const size_t length = static_cast<size_t>(KaiserLength(kResamplerStopbandDb, (stopband - passband) / inputRate));
	_length = (length + kComplexPerVector - 1) / kComplexPerVector * kComplexPerVector;

	_filters.Reset((kFilterCount + 1) * _length);
	const double reach = static_cast<double>(_length) / 2;
	std::vector<double> filter(_length);
	for (size_t i = 0; i <= kFilterCount; ++i)
	{
		double sum = 0;
		for (size_t k = 0; k < _length; ++k)
		{
			const double distance = static_cast<double>(k) - (reach - 1) - static_cast<double>(i) / kFilterCount;
			const double angle = 2 * std::numbers::pi * cutoff * distance;
			const double ideal = angle == 0 ? 1 : std::sin(angle) / angle;
			filter[k] = ideal * KaiserWindow(distance / reach, kResamplerStopbandDb);
			sum += filter[k];
		}
		// A constant signal has to keep its level at every position
		for (size_t k = 0; k < _length; ++k)
			_filters[i * _length + k] = static_cast<float>(filter[k] / sum);
	}
	_samples.Reset(_length + static_cast<size_t>(maxInputSamples));
	Reset();
}

void Resampler::SetCorrection(double factor)
{
	assert(std::abs(factor - 1) <= kMaxCorrection);
	_correctedStep = _step / factor;
}

void Resampler::Reset()
{
	// The first output sample comes with the first input sample
	_sampleCount = _length - 1;
	std::ranges::fill(_samples.Span().first(_sampleCount), 0.0f);
	_position = 0;
}

std::complex<float> Resampler::Interpolate(double position) const
{
	const size_t first = static_cast<size_t>(position);
	const double filterPosition = (position - static_cast<double>(first)) * kFilterCount;
	const size_t filterIndex = static_cast<size_t>(filterPosition);
	const float* const before = &_filters[filterIndex * _length];
	const float* const after = before + _length;

	base::Float8 sumBefore;
	base::Float8 sumAfter;
	for (size_t k = 0; k < _length; k += kComplexPerVector)
	{
		const base::Float8 samples = base::Float8::Load(&_samples[first + k]);
		sumBefore = MultiplyAdd(samples, base::Float8::LoadTwice(before + k), sumBefore);
		sumAfter = MultiplyAdd(samples, base::Float8::LoadTwice(after + k), sumAfter);
	}
	const float weight = static_cast<float>(filterPosition - static_cast<double>(filterIndex));
	return MultiplyAdd(sumAfter - sumBefore, base::Float8(weight), sumBefore).ComplexSum();
}

int Resampler::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	assert(_sampleCount + input.size() <= _samples.Size());
	std::ranges::copy(input, &_samples[_sampleCount]);
	_sampleCount += input.size();

	int count = 0;
	const double end = static_cast<double>(_sampleCount + 1) - static_cast<double>(_length);
	for (; _position < end; _position += _correctedStep)
		output[count++] = Interpolate(_position);

	// With a large step, the next output sample may need only samples that aren't there yet
	const size_t used = std::min(static_cast<size_t>(_position), _sampleCount);
	std::copy(&_samples[used], &_samples[_sampleCount], _samples.Data());
	_sampleCount -= used;
	_position -= static_cast<double>(used);
	return count;
}

} // namespace dsp
