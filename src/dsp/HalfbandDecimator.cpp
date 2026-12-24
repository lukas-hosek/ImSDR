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
// Four vectors: with fewer, the CPU would wait for each addition before it can begin the next one
constexpr size_t kResultsAtOnce = 4 * base::Float8::kComplexSize;

HalfbandDecimator::HalfbandDecimator(double passband)
	: _coefficients(DesignHalfband(passband, kDesignStopbandDb)),
	  _even(base::kPageSize / sizeof(std::complex<float>)), _odd(_even.Size())
{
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
	if (_isNextOdd && !input.empty())
	{
		_odd[_oddCount++] = input.front();
		input = input.subspan(1);
		_isNextOdd = false;
	}
	std::complex<float>* const even = &_even[_evenCount];
	std::complex<float>* const odd = &_odd[_oddCount];
	const size_t pairCount = input.size() / 2;
	size_t i = 0;
	for (; i + base::Float8::kComplexSize <= pairCount; i += base::Float8::kComplexSize)
	{
		const auto [evens, odds] = base::SplitEvenOdd(base::Float8::Load(&input[2 * i]),
			base::Float8::Load(&input[2 * i + base::Float8::kComplexSize]));
		evens.Store(even + i);
		odds.Store(odd + i);
	}
	for (; i < pairCount; ++i)
	{
		even[i] = input[2 * i];
		odd[i] = input[2 * i + 1];
	}
	_evenCount += pairCount;
	_oddCount += pairCount;
	if (input.size() % 2 != 0)
	{
		_even[_evenCount++] = input.back();
		_isNextOdd = true;
	}
}

int HalfbandDecimator::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	// The last results of a piece are calculated together with some behind its end
	const size_t room = _odd.Size() - 2 * _coefficients.size() - kResultsAtOnce;
	const size_t pieceSamples = 2 * (room / kResultsAtOnce * kResultsAtOnce);
	size_t outputCount = 0;
	while (!input.empty())
	{
		const size_t count = std::min(input.size(), pieceSamples);
		outputCount += ProcessPiece(input.first(count), output + outputCount);
		input = input.subspan(count);
	}
	return static_cast<int>(outputCount);
}

size_t HalfbandDecimator::ProcessPiece(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	Split(input);
	const size_t outputCount = _oddCount - (2 * _coefficients.size() - 1);
	assert(outputCount <= _evenCount);
	size_t i = 0;
	for (; i + kResultsAtOnce <= outputCount; i += kResultsAtOnce)
		Calculate(i, output + i);
	if (i < outputCount)
	{
		std::array<std::complex<float>, kResultsAtOnce> last;
		Calculate(i, last.data());
		std::copy_n(last.begin(), outputCount - i, output + i);
	}

	std::copy(&_even[outputCount], &_even[_evenCount], _even.Data());
	std::copy(&_odd[outputCount], &_odd[_oddCount], _odd.Data());
	_evenCount -= outputCount;
	_oddCount -= outputCount;
	return outputCount;
}

void HalfbandDecimator::Calculate(size_t position, std::complex<float>* results) const
{
	constexpr size_t kVector = base::Float8::kComplexSize;
	const base::Float8 half(0.5f);
	const std::complex<float>* const even = &_even[position];
	base::Float8 a = half * base::Float8::Load(even);
	base::Float8 b = half * base::Float8::Load(even + kVector);
	base::Float8 c = half * base::Float8::Load(even + 2 * kVector);
	base::Float8 d = half * base::Float8::Load(even + 3 * kVector);
	const std::complex<float>* after = &_odd[position + _coefficients.size()];
	const std::complex<float>* before = after - 1;
	for (const float value : _coefficients)
	{
		const base::Float8 coefficient(value);
		const auto addPair = [&](size_t offset, base::Float8 sum)
		{
			return MultiplyAdd(base::Float8::Load(before + offset) + base::Float8::Load(after + offset), coefficient,
				sum);
		};
		a = addPair(0, a);
		b = addPair(kVector, b);
		c = addPair(2 * kVector, c);
		d = addPair(3 * kVector, d);
		++after;
		--before;
	}
	a.Store(results);
	b.Store(results + kVector);
	c.Store(results + 2 * kVector);
	d.Store(results + 3 * kVector);
}

} // namespace dsp
