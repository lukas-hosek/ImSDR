// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/FirFilter.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>

namespace dsp
{

FirFilter::FirFilter(size_t length, int maxInputSamples)
	: _real(length), _imaginary(length),
	  // Vectors may read up to one vector behind the end
	  _samples(length - 1 + static_cast<size_t>(maxInputSamples) + base::Float8::kComplexSize)
{
}

void FirFilter::SetCoefficient(size_t delay, std::complex<double> value)
{
	const size_t index = Length() - 1 - delay;
	_real[index] = static_cast<float>(value.real());
	_imaginary[index] = static_cast<float>(value.imag());
}

void FirFilter::Process(std::span<std::complex<float>> samples)
{
	const size_t length = Length();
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
	for (; i + base::Float8::kComplexSize <= samples.size(); i += base::Float8::kComplexSize)
		calculate(i).Store(&samples[i]);
	if (i < samples.size())
	{
		std::array<std::complex<float>, base::Float8::kComplexSize> last;
		calculate(i).Store(last.data());
		std::copy_n(last.begin(), samples.size() - i, &samples[i]);
	}
	std::copy_n(&_samples[samples.size()], length - 1, _samples.Data());
}

void FirFilter::Reset() { std::ranges::fill(_samples.Span().first(Length() - 1), 0.0f); }

} // namespace dsp
