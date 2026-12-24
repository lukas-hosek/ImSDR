// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/FirFilter.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>

namespace dsp
{

// From here on, multiplying spectra is faster
constexpr size_t kLongFilter = 100;
// Four vectors: with fewer, the CPU would wait for each addition before it can begin the next one
constexpr size_t kResultsAtOnce = 4 * base::Float8::kComplexSize;

FirFilter::FirFilter(size_t length) : _length(length)
{
	if (length >= kLongFilter)
	{
		_convolver.emplace(length);
		return;
	}
	_real.Reset(length);
	_imaginary.Reset(length);
	_samples.Reset(base::kPageSize / sizeof(std::complex<float>));
}

void FirFilter::SetCoefficients(std::span<const std::complex<float>> coefficients)
{
	assert(coefficients.size() == _length);
	if (_convolver)
	{
		_convolver->SetCoefficients(coefficients);
		return;
	}
	_isSymmetric = _length % 2 != 0;
	for (size_t i = 0; i < _length; ++i)
	{
		const std::complex<float> coefficient = coefficients[_length - 1 - i];
		_real[i] = coefficient.real();
		_imaginary[i] = coefficient.imag();
		_isSymmetric = _isSymmetric && coefficient.imag() == 0 && coefficient.real() == coefficients[i].real();
	}
}

void FirFilter::Process(std::span<std::complex<float>> samples)
{
	if (_convolver)
	{
		_convolver->Process(samples);
		return;
	}
	// The last results of a piece are calculated together with some behind its end
	const size_t room = _samples.Size() - (_length - 1) - kResultsAtOnce;
	const size_t pieceSamples = room / kResultsAtOnce * kResultsAtOnce;
	while (!samples.empty())
	{
		const size_t count = std::min(samples.size(), pieceSamples);
		ProcessPiece(samples.first(count));
		samples = samples.subspan(count);
	}
}

void FirFilter::ProcessPiece(std::span<std::complex<float>> samples)
{
	std::copy_n(samples.data(), samples.size(), &_samples[_length - 1]);
	const auto calculate = [this](size_t position, std::complex<float>* results)
	{
		if (_isSymmetric)
			CalculateSymmetric(&_samples[position], results);
		else
			Calculate(&_samples[position], results);
	};
	size_t i = 0;
	for (; i + kResultsAtOnce <= samples.size(); i += kResultsAtOnce)
		calculate(i, &samples[i]);
	if (i < samples.size())
	{
		std::array<std::complex<float>, kResultsAtOnce> last;
		calculate(i, last.data());
		std::copy_n(last.begin(), samples.size() - i, &samples[i]);
	}
	std::copy_n(&_samples[samples.size()], _length - 1, _samples.Data());
}

void FirFilter::Calculate(const std::complex<float>* samples, std::complex<float>* results) const
{
	base::Float8 realA, realB, realC, realD;
	base::Float8 imaginaryA, imaginaryB, imaginaryC, imaginaryD;
	for (size_t i = 0; i < _length; ++i, ++samples)
	{
		const base::Float8 real(_real[i]);
		const base::Float8 imaginary(_imaginary[i]);
		const base::Float8 a = base::Float8::Load(samples);
		const base::Float8 b = base::Float8::Load(samples + base::Float8::kComplexSize);
		const base::Float8 c = base::Float8::Load(samples + 2 * base::Float8::kComplexSize);
		const base::Float8 d = base::Float8::Load(samples + 3 * base::Float8::kComplexSize);
		realA = MultiplyAdd(a, real, realA);
		realB = MultiplyAdd(b, real, realB);
		realC = MultiplyAdd(c, real, realC);
		realD = MultiplyAdd(d, real, realD);
		imaginaryA = MultiplyAdd(a, imaginary, imaginaryA);
		imaginaryB = MultiplyAdd(b, imaginary, imaginaryB);
		imaginaryC = MultiplyAdd(c, imaginary, imaginaryC);
		imaginaryD = MultiplyAdd(d, imaginary, imaginaryD);
	}
	AddTimesI(realA, imaginaryA).Store(results);
	AddTimesI(realB, imaginaryB).Store(results + base::Float8::kComplexSize);
	AddTimesI(realC, imaginaryC).Store(results + 2 * base::Float8::kComplexSize);
	AddTimesI(realD, imaginaryD).Store(results + 3 * base::Float8::kComplexSize);
}

// Adds up the two samples of each coefficient first, which saves half of the multiplications
void FirFilter::CalculateSymmetric(const std::complex<float>* samples, std::complex<float>* results) const
{
	const size_t half = _length / 2;
	const std::complex<float>* const middle = samples + half;
	const base::Float8 center(_real[half]);
	base::Float8 a = base::Float8::Load(middle) * center;
	base::Float8 b = base::Float8::Load(middle + base::Float8::kComplexSize) * center;
	base::Float8 c = base::Float8::Load(middle + 2 * base::Float8::kComplexSize) * center;
	base::Float8 d = base::Float8::Load(middle + 3 * base::Float8::kComplexSize) * center;
	for (size_t distance = 1; distance <= half; ++distance)
	{
		const base::Float8 coefficient(_real[half + distance]);
		const auto addPair = [&](size_t offset, base::Float8 sum)
		{
			const base::Float8 pair =
				base::Float8::Load(middle + offset + distance) + base::Float8::Load(middle + offset - distance);
			return MultiplyAdd(pair, coefficient, sum);
		};
		a = addPair(0, a);
		b = addPair(base::Float8::kComplexSize, b);
		c = addPair(2 * base::Float8::kComplexSize, c);
		d = addPair(3 * base::Float8::kComplexSize, d);
	}
	a.Store(results);
	b.Store(results + base::Float8::kComplexSize);
	c.Store(results + 2 * base::Float8::kComplexSize);
	d.Store(results + 3 * base::Float8::kComplexSize);
}

void FirFilter::Reset()
{
	if (_convolver)
		_convolver->Reset();
	else
		std::ranges::fill(_samples.Span().first(_length - 1), 0.0f);
}

} // namespace dsp
