// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/DecimationFilter.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <complex>
#include <numbers>

namespace dsp
{

constexpr size_t kSamplesInVector = base::Float8::kComplexSize;
constexpr size_t kFloatsForVector = 2 * base::Float8::kSize; // of the coefficients

DecimationFilter::DecimationFilter(int factor, double passband, int maxInputSamples)
	: _factor(static_cast<size_t>(factor)), _response(DesignDecimation(factor, passband, kSamplesInVector)),
	  _coefficients(_response.size() / kSamplesInVector * kFloatsForVector), _joint(3 * _response.size()),
	  _results(static_cast<size_t>(maxInputSamples) / _factor + 1)
{
	assert(_factor == 2 || _factor == 4 || _factor == 8);
	TurnResponse();
	Reset();
}

void DecimationFilter::SetShift(double shift)
{
	if (shift == _shift)
		return;
	_shift = shift;
	TurnResponse();
}

void DecimationFilter::TurnResponse()
{
	// Around the middle, so that the phase doesn't jump when the shift changes
	const auto middle = static_cast<double>(_response.size() / 2);
	for (size_t i = 0; i < _response.size(); ++i)
	{
		const double angle = 2 * std::numbers::pi * _shift * (static_cast<double>(i) - middle);
		const std::complex<float> coefficient(_response[i] * std::polar(1.0, angle));
		const size_t inVector = i % kSamplesInVector;
		float* const place = &_coefficients[i / kSamplesInVector * kFloatsForVector + 2 * inVector];
		place[0] = place[1] = coefficient.real();
		place[base::Float8::kSize] = place[base::Float8::kSize + 1] = coefficient.imag();
	}
}

void DecimationFilter::Reset()
{
	// So that the first result comes with the last of the first samples
	_leftOver = _response.size() - _factor;
	std::ranges::fill(_joint.Span().first(_leftOver), 0.0f);
}

std::span<std::complex<float>> DecimationFilter::Process(std::span<const std::complex<float>> input)
{
	const size_t length = _response.size();
	const auto fitting = [this, length](size_t samples)
	{
		return samples < length ? 0 : (samples - length) / _factor + 1;
	};
	assert(fitting(_leftOver + input.size()) <= _results.Size());

	// The results that need samples of the call before, from a copy
	const size_t added = std::min(input.size(), 2 * length);
	std::copy_n(input.data(), added, &_joint[_leftOver]);
	const size_t jointCount = std::min(fitting(_leftOver + added), (_leftOver + _factor - 1) / _factor);
	Calculate(_joint.Data(), jointCount, _results.Data());
	const size_t jointEnd = jointCount * _factor;
	if (jointEnd < _leftOver)
	{
		// All of the input is in the copy, and not enough
		std::copy(&_joint[jointEnd], _joint.Data() + _leftOver + added, _joint.Data());
		_leftOver += added - jointEnd;
		return _results.Span().first(jointCount);
	}

	// The others, straight from the input
	input = input.subspan(jointEnd - _leftOver);
	const size_t count = fitting(input.size());
	Calculate(input.data(), count, _results.Data() + jointCount);
	input = input.subspan(count * _factor);
	std::ranges::copy(input.data(), input.data() + input.size(), _joint.Data());
	_leftOver = input.size();
	return _results.Span().first(jointCount + count);
}

// The factor is known when the loops are compiled, which leaves the CPU fewer addresses to calculate
void DecimationFilter::Calculate(const std::complex<float>* samples, size_t count, std::complex<float>* results) const
{
	switch (_factor)
	{
	case 2:
		CalculateBy<2>(samples, count, results);
		break;
	case 4:
		CalculateBy<4>(samples, count, results);
		break;
	default:
		CalculateBy<8>(samples, count, results);
		break;
	}
}

template <size_t kFactor>
void DecimationFilter::CalculateBy(const std::complex<float>* samples, size_t count,
	std::complex<float>* results) const
{
	const bool isShifted = _shift != 0;
	size_t i = 0;
	for (; i + kSamplesInVector <= count; i += kSamplesInVector)
	{
		if (isShifted)
			CalculateFourShifted<kFactor>(samples + i * kFactor, results + i);
		else
			CalculateFour<kFactor>(samples + i * kFactor, results + i);
	}
	for (; i < count; ++i)
	{
		// The same one four times, as there may be no samples for the next ones
		std::array<std::complex<float>, kSamplesInVector> same;
		if (isShifted)
			CalculateFourShifted<0>(samples + i * kFactor, same.data());
		else
			CalculateFour<0>(samples + i * kFactor, same.data());
		results[i] = same[0];
	}
}

// Four results, whose samples begin this far apart
template <size_t kDistance>
void DecimationFilter::CalculateFour(const std::complex<float>* samples, std::complex<float>* results) const
{
	base::Float8 a, b, c, d;
	const float* const end = _coefficients.Data() + _coefficients.Size();
	for (const float* place = _coefficients.Data(); place != end; place += kFloatsForVector, samples += kSamplesInVector)
	{
		const base::Float8 coefficients = base::Float8::Load(place);
		a = MultiplyAdd(coefficients, base::Float8::Load(samples), a);
		b = MultiplyAdd(coefficients, base::Float8::Load(samples + kDistance), b);
		c = MultiplyAdd(coefficients, base::Float8::Load(samples + 2 * kDistance), c);
		d = MultiplyAdd(coefficients, base::Float8::Load(samples + 3 * kDistance), d);
	}
	ComplexSums(a, b, c, d).Store(results);
}

template <size_t kDistance>
void DecimationFilter::CalculateFourShifted(const std::complex<float>* samples, std::complex<float>* results) const
{
	base::Float8 realA, realB, realC, realD;
	base::Float8 imaginaryA, imaginaryB, imaginaryC, imaginaryD;
	const float* const end = _coefficients.Data() + _coefficients.Size();
	for (const float* place = _coefficients.Data(); place != end; place += kFloatsForVector, samples += kSamplesInVector)
	{
		const base::Float8 real = base::Float8::Load(place);
		const base::Float8 imaginary = base::Float8::Load(place + base::Float8::kSize);
		const base::Float8 a = base::Float8::Load(samples);
		const base::Float8 b = base::Float8::Load(samples + kDistance);
		const base::Float8 c = base::Float8::Load(samples + 2 * kDistance);
		const base::Float8 d = base::Float8::Load(samples + 3 * kDistance);
		realA = MultiplyAdd(a, real, realA);
		realB = MultiplyAdd(b, real, realB);
		realC = MultiplyAdd(c, real, realC);
		realD = MultiplyAdd(d, real, realD);
		imaginaryA = MultiplyAdd(a, imaginary, imaginaryA);
		imaginaryB = MultiplyAdd(b, imaginary, imaginaryB);
		imaginaryC = MultiplyAdd(c, imaginary, imaginaryC);
		imaginaryD = MultiplyAdd(d, imaginary, imaginaryD);
	}
	AddTimesI(ComplexSums(realA, realB, realC, realD),
		ComplexSums(imaginaryA, imaginaryB, imaginaryC, imaginaryD)).Store(results);
}

} // namespace dsp
