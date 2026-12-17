// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BandFilter.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr size_t kComplexPerVector = base::Float8::kSize / 2;
constexpr double kBandStopbandDb = 82;

BandFilter::BandFilter(double sampleRate, double transition, int maxInputSamples) : _sampleRate(sampleRate)
{
	// Odd, so that there is one in the middle
	const size_t length = static_cast<size_t>(KaiserLength(kBandStopbandDb, transition / sampleRate)) | 1;
	_window.Reset(length);
	_real.Reset(length);
	_imaginary.Reset(length);
	const double reach = static_cast<double>(length / 2) + 1;
	for (size_t i = 0; i < length; ++i)
	{
		const double distance = static_cast<double>(i) - static_cast<double>(length / 2);
		_window[i] = static_cast<float>(KaiserWindow(distance / reach, kBandStopbandDb));
	}
	// Vectors may read up to one vector behind the end
	_samples.Reset(length - 1 + static_cast<size_t>(maxInputSamples) + kComplexPerVector);
}

void BandFilter::SetEdges(double low, double high)
{
	assert(low < high);
	if (low == _low && high == _high)
		return;
	_low = low;
	_high = high;
	const double center = std::numbers::pi * (high + low) / _sampleRate;
	const double halfWidth = std::numbers::pi * (high - low) / _sampleRate;
	const size_t length = _window.Size();
	double sum = 0;
	for (size_t i = 0; i < length; ++i)
	{
		// The other way round, because the samples aren't
		const double distance = static_cast<double>(length / 2) - static_cast<double>(i);
		const double angle = halfWidth * distance;
		const double lowpass = (angle == 0 ? 1 : std::sin(angle) / angle) * _window[i];
		sum += lowpass;
		_real[i] = static_cast<float>(lowpass * std::cos(center * distance));
		_imaginary[i] = static_cast<float>(lowpass * std::sin(center * distance));
	}
	// A signal in the middle of the band keeps its level
	const float scale = static_cast<float>(1 / sum);
	for (size_t i = 0; i < length; ++i)
	{
		_real[i] *= scale;
		_imaginary[i] *= scale;
	}
}

void BandFilter::Process(std::span<std::complex<float>> samples)
{
	const size_t length = _window.Size();
	std::ranges::copy(samples, &_samples[length - 1]);

	// Four results at once
	const auto calculate = [this, length](size_t position)
	{
		base::Float8 real;
		base::Float8 imaginary;
		for (size_t i = 0; i < length; ++i)
		{
			const base::Float8 values = base::Float8::Load(&_samples[position + i]);
			real = MultiplyAdd(values, base::Float8(_real[i]), real);
			imaginary = MultiplyAdd(values, base::Float8(_imaginary[i]), imaginary);
		}
		return AddTimesI(real, imaginary);
	};
	size_t i = 0;
	for (; i + kComplexPerVector <= samples.size(); i += kComplexPerVector)
		calculate(i).Store(&samples[i]);
	if (i < samples.size())
	{
		std::array<std::complex<float>, kComplexPerVector> last;
		calculate(i).Store(last.data());
		std::copy_n(last.begin(), samples.size() - i, &samples[i]);
	}
	std::copy_n(&_samples[samples.size()], length - 1, _samples.Data());
}

void BandFilter::Reset() { std::ranges::fill(_samples.Span().first(_window.Size() - 1), 0.0f); }

} // namespace dsp
