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

// The transforms of size 3 of the values at the same place of a, b and c, which get the results
template <bool kIsInverse>
static void TransformThree(base::Float8& a, base::Float8& b, base::Float8& c)
{
	const base::Float8 sum = b + c;
	const base::Float8 difference = (b - c) * base::Float8(std::numbers::sqrt3_v<float> / 2);
	const base::Float8 middle = a - sum * base::Float8(0.5f);
	a = a + sum;
	const base::Float8 plus = AddTimesI(middle, difference);
	const base::Float8 minus = SubtractTimesI(middle, difference);
	b = kIsInverse ? plus : minus;
	c = kIsInverse ? minus : plus;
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
	assert(size % 16 == 0 && std::has_single_bit(size % 3 == 0 ? size / 3 : size));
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
	for (size_t stepSize = size / 4; stepSize % 4 == 0; stepSize /= 4)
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
	for (; size % 4 == 0; size /= 4, transformCount *= 4)
	{
		turns = Step<kIsInverse>(from, to, size, transformCount, turns);
		std::swap(from, to);
	}
	if (size > 1)
	{
		LastStep<kIsInverse>(from, to, size, transformCount);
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

template <bool kIsInverse>
void Fft::LastStep(const std::complex<float>* from, std::complex<float>* to, size_t size, size_t transformCount)
{
	for (size_t i = 0; i < transformCount; i += kValuesAtOnce)
	{
		const auto load = [&](size_t place) { return base::Float8::Load(from + place * transformCount + i); };
		const auto store = [&](size_t line, base::Float8 value) { value.Store(to + line * transformCount + i); };
		if (size == 2)
		{
			store(0, load(0) + load(1));
			store(1, load(0) - load(1));
		}
		else if (size == 3)
		{
			base::Float8 a = load(0);
			base::Float8 b = load(1);
			base::Float8 c = load(2);
			TransformThree<kIsInverse>(a, b, c);
			store(0, a);
			store(1, b);
			store(2, c);
		}
		else
		{
			// As 2 and 3 have no common factor, two transforms of size 3 are enough
			base::Float8 evenA = load(0) + load(3);
			base::Float8 evenB = load(2) + load(5);
			base::Float8 evenC = load(4) + load(1);
			base::Float8 oddA = load(0) - load(3);
			base::Float8 oddB = load(2) - load(5);
			base::Float8 oddC = load(4) - load(1);
			TransformThree<kIsInverse>(evenA, evenB, evenC);
			TransformThree<kIsInverse>(oddA, oddB, oddC);
			store(0, evenA);
			store(4, evenB);
			store(2, evenC);
			store(3, oddA);
			store(1, oddB);
			store(5, oddC);
		}
	}
}

} // namespace dsp
