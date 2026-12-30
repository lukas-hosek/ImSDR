// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/PhaseTracker.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <numbers>

namespace dsp
{

using base::Float8;

// Vectors of eight symbols whose powers are added up side by side
constexpr size_t kSumsAtOnce = 2;

PhaseTracker::PhaseTracker(int power, size_t blockSymbols, size_t reach, size_t maxSymbols)
	: _power(power), _blockSymbols(blockSymbols), _reach(reach), _sums(maxSymbols / blockSymbols + 1),
	  _phases(maxSymbols / blockSymbols), _offsets(2 * blockSymbols)
{
	assert((power == 2 || power == 4) && blockSymbols % (kSumsAtOnce * Float8::kSize) == 0);
	for (size_t i = 0; i < _offsets.size(); ++i)
		_offsets[i] = static_cast<float>(i) - static_cast<float>(blockSymbols) / 2;
}

void PhaseTracker::Measure(std::span<const std::complex<float>> symbols, Sides sides)
{
	_blockCount = symbols.size() / _blockSymbols;
	assert(_blockCount <= _phases.size());
	for (size_t block = 0; block < _blockCount; ++block)
		_sums[block + 1] = _sums[block] + AddPowers(symbols.subspan(block * _blockSymbols, _blockSymbols));
	double last = 0; // of the power
	for (size_t begin = 0; begin < _blockCount; begin += Float8::kSize)
	{
		const size_t count = std::min(Float8::kSize, _blockCount - begin);
		std::array<float, Float8::kSize> reals{};
		std::array<float, Float8::kSize> imaginaries{};
		for (size_t i = 0; i < count; ++i)
		{
			const size_t block = begin + i;
			const size_t first = sides.before ? block - std::min(block, _reach) : block;
			const size_t end = std::min(block + (sides.after ? _reach : 0) + 1, _blockCount);
			const std::complex<float> sum(_sums[end] - _sums[first]);
			reals[i] = sum.real();
			imaginaries[i] = sum.imag();
		}
		std::array<float, Float8::kSize> angles;
		Angle(Float8::Load(reals.data()), Float8::Load(imaginaries.data())).Store(angles.data());
		for (size_t i = 0; i < count; ++i)
		{
			// The phase of the power can only be told up to whole turns. The nearest one to that before is the right one.
			constexpr double kTurn = 2 * std::numbers::pi;
			const double phase = angles[i];
			last = begin + i == 0 ? phase : phase + kTurn * std::nearbyint((last - phase) / kTurn);
			_phases[begin + i] = last / _power;
		}
	}
}

// Without their data, the symbols all have the same phase: 0 if the signal isn't turned
std::complex<double> PhaseTracker::AddPowers(std::span<const std::complex<float>> block) const
{
	std::array<Float8, kSumsAtOnce> reals;
	std::array<Float8, kSumsAtOnce> imaginaries; // half of them for the square, and a quarter for the fourth power
	for (size_t i = 0; i < block.size(); i += kSumsAtOnce * Float8::kSize)
	{
		for (size_t sum = 0; sum < kSumsAtOnce; ++sum)
		{
			const std::complex<float>* const source = &block[i + sum * Float8::kSize];
			const auto [real, imaginary] = SplitRealImaginaryUnordered(Float8::Load(source),
				Float8::Load(source + Float8::kComplexSize));
			const Float8 squareReal = MultiplySubtract(real, real, imaginary * imaginary);
			const Float8 squareHalf = real * imaginary;
			if (_power == 2)
			{
				reals[sum] += squareReal;
				imaginaries[sum] += squareHalf;
				continue;
			}
			const Float8 squareImaginary = squareHalf + squareHalf;
			reals[sum] = SubtractProduct(squareImaginary, squareImaginary,
				MultiplyAdd(squareReal, squareReal, reals[sum]));
			imaginaries[sum] = MultiplyAdd(squareReal, squareHalf, imaginaries[sum]);
		}
	}
	const std::complex<double> powers((reals[0] + reals[1]).Sum(),
		static_cast<double>((imaginaries[0] + imaginaries[1]).Sum()) * _power);
	// The symbols of QPSK lie between the axes, where the fourth power is negative
	return _power == 2 ? powers : -powers;
}

// Between the middles of two blocks, the phase is a line. Before the first one and after the last one, it stays.
template <bool kDecides>
void PhaseTracker::Process(std::span<std::complex<float>> symbols) const
{
	assert(symbols.size() / _blockSymbols == _blockCount && (!kDecides || _power == 4));
	if (_blockCount == 0)
	{
		ProcessPart<kDecides>(symbols, 0, 0);
		return;
	}
	const size_t middle = _blockSymbols / 2;
	ProcessPart<kDecides>(symbols.first(middle), _phases[0], 0);
	for (size_t block = 0; block + 1 < _blockCount; ++block)
	{
		ProcessPart<kDecides>(symbols.subspan(block * _blockSymbols + middle, _blockSymbols),
			(_phases[block] + _phases[block + 1]) / 2,
			(_phases[block + 1] - _phases[block]) / static_cast<double>(_blockSymbols));
	}
	ProcessPart<kDecides>(symbols.subspan((_blockCount - 1) * _blockSymbols + middle), _phases[_blockCount - 1], 0);
}

// phase: in the middle of a whole block. Each factor comes from its place alone, as the CPU would have to wait if each
// were made from the one before.
template <bool kDecides>
void PhaseTracker::ProcessPart(std::span<std::complex<float>> symbols, double phase, double step) const
{
	const std::complex<float> middle(std::polar(1.0, phase));
	const Float8 middleReal(middle.real());
	const Float8 middleImaginary(middle.imag());
	const Float8 steps(static_cast<float>(step));
	const auto process = [&](std::complex<float>* place, const float* offsets)
	{
		// The phase changes by at most half a turn of the power from one block to the next, so this is at most an
		// eighth of a turn. The polynomials are fitted to that, and exact to 1e-6.
		const Float8 angle = Float8::Load(offsets) * steps;
		const Float8 square = angle * angle;
		const Float8 sine = angle
			* MultiplyAdd(square, MultiplyAdd(square, Float8(0.00815303f), Float8(-0.16662837f)), Float8(1));
		const Float8 cosine = MultiplyAdd(square,
			MultiplyAdd(square, MultiplyAdd(square, Float8(-0.00135718f), Float8(0.04165416f)), Float8(-0.49999857f)),
			Float8(1));
		const Float8 turnReal = MultiplySubtract(cosine, middleReal, sine * middleImaginary);
		const Float8 turnImaginary = MultiplyAdd(cosine, middleImaginary, sine * middleReal);

		const auto [real, imaginary] = SplitRealImaginary(Float8::Load(place),
			Float8::Load(place + Float8::kComplexSize));
		Float8 resultReal = MultiplyAdd(real, turnReal, imaginary * turnImaginary);
		Float8 resultImaginary = MultiplySubtract(imaginary, turnReal, real * turnImaginary);
		if constexpr (kDecides)
		{
			const Float8 steadyReal = resultReal;
			const Float8 steadyImaginary = resultImaginary;
			resultReal = FlipWhereNegative(turnReal, steadyReal) - FlipWhereNegative(turnImaginary, steadyImaginary);
			resultImaginary = FlipWhereNegative(turnImaginary, steadyReal) + FlipWhereNegative(turnReal, steadyImaginary);
		}
		const auto [first, second] = JoinRealImaginary(resultReal, resultImaginary);
		first.Store(place);
		second.Store(place + Float8::kComplexSize);
	};
	size_t i = 0;
	for (; i + Float8::kSize <= symbols.size(); i += Float8::kSize)
		process(&symbols[i], &_offsets[i]);
	if (i < symbols.size())
	{
		std::array<std::complex<float>, Float8::kSize> rest{};
		std::copy_n(&symbols[i], symbols.size() - i, rest.begin());
		process(rest.data(), &_offsets[i]);
		std::copy_n(rest.begin(), symbols.size() - i, &symbols[i]);
	}
}

template void PhaseTracker::Process<false>(std::span<std::complex<float>> symbols) const;
template void PhaseTracker::Process<true>(std::span<std::complex<float>> symbols) const;

} // namespace dsp
