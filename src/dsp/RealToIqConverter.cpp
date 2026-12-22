// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/RealToIqConverter.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <array>
#include <cassert>

namespace dsp
{

constexpr double kIqStopbandDb = 86;

RealToIqConverter::RealToIqConverter(int maxInputSamples)
	: _coefficients(DesignHalfband(kCleanShare / 4, kIqStopbandDb))
{
	// Relative to the middle one, which is 0.5
	for (float& coefficient : _coefficients)
		coefficient *= 2;
	const size_t maxOutputSamples = static_cast<size_t>(maxInputSamples) / 2;
	_even.Reset(2 * _coefficients.size() - 1 + maxOutputSamples);
	_odd.Reset(_coefficients.size() + maxOutputSamples);
}

void RealToIqConverter::Reset()
{
	_even.Clear();
	_odd.Clear();
}

void RealToIqConverter::Split(std::span<const int16_t> input)
{
	assert(input.size() % kInputStep == 0);
	// Multiplying by 1, i, -1, -i, ... shifts the spectrum by a quarter of the rate. The filter's middle coefficient is
	// already in it.
	static constexpr std::array<float, base::Float8::kSize> kShift = {
		0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, -0.5f};
	const base::Float8 shift = base::Float8::Load(kShift.data());
	float* even = &_even[2 * _coefficients.size() - 1];
	float* odd = &_odd[_coefficients.size()];
	for (size_t i = 0; i < input.size(); i += kInputStep)
	{
		const base::Float8 first = base::Float8::Load(&input[i]) * shift;
		const base::Float8 second = base::Float8::Load(&input[i + base::Float8::kSize]) * shift;
		const auto [evenSamples, oddSamples] = base::SplitRealImaginary(first, second);
		evenSamples.Store(even);
		oddSamples.Store(odd);
		even += base::Float8::kSize;
		odd += base::Float8::kSize;
	}
}

void RealToIqConverter::DropUsed(size_t count)
{
	std::copy_n(_even.Data() + count, 2 * _coefficients.size() - 1, _even.Data());
	std::copy_n(_odd.Data() + count, _coefficients.size(), _odd.Data());
}

void RealToIqConverter::Process(std::span<const int16_t> input, int16_t* output)
{
	Split(input);
	const size_t coefficientCount = _coefficients.size();
	const size_t outputCount = input.size() / 2;
	for (size_t i = 0; i < outputCount; i += base::Float8::kSize)
	{
		// Every result is at the place of an odd sample. The filter's middle coefficient takes only that, and all
		// others that aren't zero are at the places of even ones.
		const float* const middle = &_even[i + coefficientCount];
		base::Float8 real;
		for (size_t k = 0; k < coefficientCount; ++k)
		{
			const base::Float8 pair = base::Float8::Load(middle - 1 - k) + base::Float8::Load(middle + k);
			real = MultiplyAdd(pair, base::Float8(_coefficients[k]), real);
		}
		const auto [first, second] = base::JoinRealImaginary(real, base::Float8::Load(&_odd[i]));
		first.Store(output + 2 * i);
		second.Store(output + 2 * i + base::Float8::kSize);
	}
	DropUsed(outputCount);
}

void RealToIqConverter::Skip(std::span<const int16_t> input)
{
	Split(input);
	DropUsed(input.size() / 2);
}

} // namespace dsp
