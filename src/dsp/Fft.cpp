// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Fft.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <numbers>
#include <utility>

namespace dsp
{

constexpr size_t kValuesAtOnce = base::Float8::kComplexSize;

// Stockham's method: each step reads one buffer and writes another one, where the results are already in the right
// order. A step of radix 4 turns each transform into four of a quarter of the size.

static std::complex<float> FftTurn(size_t k, size_t size)
{
	return std::complex<float>(
		std::polar(1.0, -2 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(size)));
}

// The transforms of size 4 of the values at the same place of a, b, c and d, which get the results
template <bool kIsInverse>
static void TransformFour(base::Float8& a, base::Float8& b, base::Float8& c, base::Float8& d)
{
	const base::Float8 evenSum = a + c;
	const base::Float8 evenDifference = a - c;
	const base::Float8 oddSum = b + d;
	const base::Float8 oddDifference = b - d;
	a = evenSum + oddSum;
	c = evenSum - oddSum;
	const base::Float8 plus = AddTimesI(evenDifference, oddDifference);
	const base::Float8 minus = SubtractTimesI(evenDifference, oddDifference);
	b = kIsInverse ? plus : minus;
	d = kIsInverse ? minus : plus;
}

template <bool kIsInverse>
static base::Float8 Turn(base::Float8 value, base::Float8 real, base::Float8 imaginary)
{
	return kIsInverse ? ComplexMultiplyConjugate(value, real, imaginary) : ComplexMultiply(value, real, imaginary);
}

Fft::Fft(size_t size) : _work(size), _firstTurns(3 * size)
{
	assert(std::has_single_bit(size) && size >= 16);
	float* first = _firstTurns.Data();
	for (size_t start = 0; start < size / 4; start += kValuesAtOnce)
	{
		for (size_t k = 1; k < 4; ++k, first += 4 * kValuesAtOnce)
		{
			for (size_t i = 0; i < kValuesAtOnce; ++i)
			{
				const std::complex<float> turn = FftTurn(k * (start + i), size);
				first[2 * i] = first[2 * i + 1] = turn.real();
				first[2 * (kValuesAtOnce + i)] = first[2 * (kValuesAtOnce + i) + 1] = turn.imag();
			}
		}
	}
	for (size_t stepSize = size / 4; stepSize >= 4; stepSize /= 4)
	{
		for (size_t i = 0; i < stepSize / 4; ++i)
		{
			for (size_t k = 1; k < 4; ++k)
			{
				const std::complex<float> turn = FftTurn(k * i, stepSize);
				_turns.push_back(turn.real());
				_turns.push_back(turn.imag());
			}
		}
	}
}

void Fft::Forward(std::span<std::complex<float>> values) { Transform<false>(values); }

void Fft::Inverse(std::span<std::complex<float>> values) { Transform<true>(values); }

template <bool kIsInverse>
void Fft::Transform(std::span<std::complex<float>> values)
{
	assert(values.size() == Size());
	std::complex<float>* from = values.data();
	std::complex<float>* to = _work.Data();
	FirstStep<kIsInverse>(from, to);
	std::swap(from, to);
	const float* turns = _turns.data();
	size_t size = Size() / 4;
	size_t transformCount = 4;
	for (; size >= 4; size /= 4, transformCount *= 4)
	{
		turns = Step<kIsInverse>(from, to, size, transformCount, turns);
		std::swap(from, to);
	}
	if (size == 2)
	{
		for (size_t i = 0; i < transformCount; i += kValuesAtOnce)
		{
			const base::Float8 a = base::Float8::Load(from + i);
			const base::Float8 b = base::Float8::Load(from + transformCount + i);
			(a + b).Store(to + i);
			(a - b).Store(to + transformCount + i);
		}
		std::swap(from, to);
	}
	if (from != values.data())
		std::copy_n(from, Size(), values.data());
}

// The results of each of four transforms are side by side in a vector, and have to end up one after the other
template <bool kIsInverse>
void Fft::FirstStep(const std::complex<float>* from, std::complex<float>* to) const
{
	const size_t quarter = Size() / 4;
	const float* turns = _firstTurns.Data();
	const auto turn = [&turns](base::Float8 value)
	{
		const base::Float8 real = base::Float8::Load(turns);
		const base::Float8 imaginary = base::Float8::Load(turns + base::Float8::kSize);
		turns += 2 * base::Float8::kSize;
		return Turn<kIsInverse>(value, real, imaginary);
	};
	for (size_t i = 0; i < quarter; i += kValuesAtOnce, to += 4 * kValuesAtOnce)
	{
		base::Float8 a = base::Float8::Load(from + i);
		base::Float8 b = base::Float8::Load(from + quarter + i);
		base::Float8 c = base::Float8::Load(from + 2 * quarter + i);
		base::Float8 d = base::Float8::Load(from + 3 * quarter + i);
		TransformFour<kIsInverse>(a, b, c, d);
		b = turn(b);
		c = turn(c);
		d = turn(d);
		TransposeComplex(a, b, c, d);
		a.Store(to);
		b.Store(to + kValuesAtOnce);
		c.Store(to + 2 * kValuesAtOnce);
		d.Store(to + 3 * kValuesAtOnce);
	}
}

// transformCount transforms of this size, whose values at the same place are neighbours
template <bool kIsInverse>
const float* Fft::Step(const std::complex<float>* from, std::complex<float>* to, size_t size, size_t transformCount,
	const float* turns) const
{
	const size_t quarter = size / 4 * transformCount;
	for (size_t place = 0; place < size / 4; ++place, turns += 6)
	{
		const base::Float8 realB(turns[0]);
		const base::Float8 imaginaryB(turns[1]);
		const base::Float8 realC(turns[2]);
		const base::Float8 imaginaryC(turns[3]);
		const base::Float8 realD(turns[4]);
		const base::Float8 imaginaryD(turns[5]);
		for (size_t i = 0; i < transformCount; i += kValuesAtOnce, from += kValuesAtOnce, to += kValuesAtOnce)
		{
			base::Float8 a = base::Float8::Load(from);
			base::Float8 b = base::Float8::Load(from + quarter);
			base::Float8 c = base::Float8::Load(from + 2 * quarter);
			base::Float8 d = base::Float8::Load(from + 3 * quarter);
			TransformFour<kIsInverse>(a, b, c, d);
			a.Store(to);
			Turn<kIsInverse>(b, realB, imaginaryB).Store(to + transformCount);
			Turn<kIsInverse>(c, realC, imaginaryC).Store(to + 2 * transformCount);
			Turn<kIsInverse>(d, realD, imaginaryD).Store(to + 3 * transformCount);
		}
		to += 3 * transformCount;
	}
	return turns;
}

} // namespace dsp
