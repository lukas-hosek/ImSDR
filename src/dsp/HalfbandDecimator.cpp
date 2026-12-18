// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/HalfbandDecimator.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <array>
#include <cassert>

namespace dsp
{

// The shortest filters stay up to 8 dB behind their design
constexpr double kDesignStopbandDb = 86;

HalfbandDecimator::HalfbandDecimator(double passband, int maxInputSamples)
	: _coefficients(DesignHalfband(passband, kDesignStopbandDb))
{
	// Vectors may read up to one vector behind the end
	const size_t size =
		2 * _coefficients.size() + static_cast<size_t>(maxInputSamples) / 2 + 1 + base::Float8::kComplexSize;
	_even.Reset(size);
	_odd.Reset(size);
	Reset();
}

void HalfbandDecimator::Reset()
{
	// As if there had been silence before. With these lengths, every pair of samples gives one result.
	_evenCount = _coefficients.size() - 1;
	_oddCount = 2 * _coefficients.size() - 1;
	std::ranges::fill(_even.Span().first(_evenCount), 0.0f);
	std::ranges::fill(_odd.Span().first(_oddCount), 0.0f);
	_isNextOdd = false;
}

void HalfbandDecimator::Split(std::span<const std::complex<float>> input)
{
	size_t i = 0;
	if (_isNextOdd && !input.empty())
		_odd[_oddCount++] = input[i++];
	for (; i + 2 * base::Float8::kComplexSize <= input.size(); i += 2 * base::Float8::kComplexSize)
	{
		const auto [even, odd] = base::SplitEvenOdd(base::Float8::Load(&input[i]),
			base::Float8::Load(&input[i + base::Float8::kComplexSize]));
		even.Store(&_even[_evenCount]);
		odd.Store(&_odd[_oddCount]);
		_evenCount += base::Float8::kComplexSize;
		_oddCount += base::Float8::kComplexSize;
	}
	for (; i + 2 <= input.size(); i += 2)
	{
		_even[_evenCount++] = input[i];
		_odd[_oddCount++] = input[i + 1];
	}
	if (i < input.size())
		_even[_evenCount++] = input[i];
	_isNextOdd = (static_cast<size_t>(_isNextOdd) + input.size()) % 2 != 0;
}

int HalfbandDecimator::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	Split(input);
	const size_t coefficientCount = _coefficients.size();
	const size_t outputCount = _oddCount - (2 * coefficientCount - 1);
	assert(outputCount <= _evenCount);

	// Four results at once
	const auto calculate = [this, coefficientCount](size_t position)
	{
		const std::complex<float>* const middle = &_odd[position + coefficientCount];
		base::Float8 sum = base::Float8(0.5f) * base::Float8::Load(&_even[position]);
		for (size_t k = 0; k < coefficientCount; ++k)
		{
			const base::Float8 pair = base::Float8::Load(middle - 1 - k) + base::Float8::Load(middle + k);
			sum = MultiplyAdd(pair, base::Float8(_coefficients[k]), sum);
		}
		return sum;
	};
	size_t i = 0;
	for (; i + base::Float8::kComplexSize <= outputCount; i += base::Float8::kComplexSize)
		calculate(i).Store(output + i);
	if (i < outputCount)
	{
		std::array<std::complex<float>, base::Float8::kComplexSize> last;
		calculate(i).Store(last.data());
		std::copy_n(last.begin(), outputCount - i, output + i);
	}

	std::copy(&_even[outputCount], &_even[_evenCount], _even.Data());
	std::copy(&_odd[outputCount], &_odd[_oddCount], _odd.Data());
	_evenCount -= outputCount;
	_oddCount -= outputCount;
	return static_cast<int>(outputCount);
}

HalfbandCascade::HalfbandCascade(int factor, int maxInputSamples)
{
	// Of the final sample rate
	constexpr double kPassband = 0.45;
	for (int remaining = factor; remaining > 1; remaining /= 2)
	{
		assert(remaining % 2 == 0);
		// The first stages run at the highest rates, but only have to protect what the last one keeps: they are short
		_stages.emplace_back(kPassband / remaining, maxInputSamples);
		maxInputSamples = maxInputSamples / 2 + 1;
	}
}

int HalfbandCascade::Process(std::span<std::complex<float>> samples, std::complex<float>* output)
{
	if (_stages.empty())
	{
		if (output != samples.data())
			std::ranges::copy(samples, output);
		return static_cast<int>(samples.size());
	}
	for (size_t i = 0; i + 1 < _stages.size(); ++i)
		samples = samples.first(static_cast<size_t>(_stages[i].Process(samples, samples.data())));
	return _stages.back().Process(samples, output);
}

void HalfbandCascade::Reset()
{
	for (HalfbandDecimator& stage : _stages)
		stage.Reset();
}

} // namespace dsp
