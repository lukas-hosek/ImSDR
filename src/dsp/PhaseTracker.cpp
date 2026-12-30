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

PhaseTracker::PhaseTracker(int power, size_t blockSymbols, size_t reach, size_t maxSymbols)
	: _power(power), _blockSymbols(blockSymbols), _reach(reach), _sums(maxSymbols / blockSymbols + 1),
	  _phases(maxSymbols / blockSymbols)
{
	assert((power == 2 || power == 4) && blockSymbols % (2 * Float8::kComplexSize) == 0);
}

void PhaseTracker::Measure(std::span<const std::complex<float>> symbols, Sides sides)
{
	_blockCount = symbols.size() / _blockSymbols;
	assert(_blockCount <= _phases.size());
	for (size_t block = 0; block < _blockCount; ++block)
		_sums[block + 1] = _sums[block] + AddPowers(symbols.subspan(block * _blockSymbols, _blockSymbols));
	double last = 0; // of the power
	for (size_t block = 0; block < _blockCount; ++block)
	{
		const size_t first = sides.before ? block - std::min(block, _reach) : block;
		const size_t end = std::min(block + (sides.after ? _reach : 0) + 1, _blockCount);
		// The phase of the power can only be told up to whole turns. The nearest one to that before is the right one.
		constexpr double kTurn = 2 * std::numbers::pi;
		const double phase = std::arg(_sums[end] - _sums[first]);
		last = block == 0 ? phase : last + std::remainder(phase - last, kTurn);
		_phases[block] = last / _power;
	}
}

// Without their data, the symbols all have the same phase: 0 if the signal isn't turned
std::complex<double> PhaseTracker::AddPowers(std::span<const std::complex<float>> block) const
{
	Float8 sum;
	for (size_t i = 0; i < block.size(); i += Float8::kComplexSize)
	{
		const Float8 values = Float8::Load(&block[i]);
		const Float8 squares = ComplexMultiply(values, values);
		sum += _power == 2 ? squares : ComplexMultiply(squares, squares);
	}
	const std::complex<double> powers(sum.ComplexSum());
	// The symbols of QPSK lie between the axes, where the fourth power is negative
	return _power == 2 ? powers : -powers;
}

// Between the middles of two blocks, the phase is a line. Before the first one and after the last one, it stays.
void PhaseTracker::Turn(std::span<std::complex<float>> symbols, double direction) const
{
	assert(symbols.size() / _blockSymbols == _blockCount);
	if (_blockCount == 0)
		return;
	const auto turn = [](std::span<std::complex<float>> part, double phase, double step)
	{
		std::array<std::complex<float>, Float8::kComplexSize> factors;
		for (size_t i = 0; i < factors.size(); ++i)
			factors[i] = std::complex<float>(std::polar(1.0, phase + static_cast<double>(i) * step));
		Float8 current = Float8::Load(factors.data());
		const Float8 next = Float8::Repeat(
			std::complex<float>(std::polar(1.0, step * static_cast<double>(Float8::kComplexSize))));
		size_t i = 0;
		for (; i + Float8::kComplexSize <= part.size(); i += Float8::kComplexSize)
		{
			ComplexMultiply(Float8::Load(&part[i]), current).Store(&part[i]);
			current = ComplexMultiply(current, next);
		}
		current.Store(factors.data());
		for (size_t k = 0; i < part.size(); ++i, ++k)
			part[i] *= factors[k];
	};

	const size_t middle = _blockSymbols / 2;
	turn(symbols.first(middle), direction * _phases[0], 0);
	for (size_t block = 0; block + 1 < _blockCount; ++block)
	{
		const double step = (_phases[block + 1] - _phases[block]) / static_cast<double>(_blockSymbols);
		turn(symbols.subspan(block * _blockSymbols + middle, _blockSymbols), direction * _phases[block],
			direction * step);
	}
	turn(symbols.subspan((_blockCount - 1) * _blockSymbols + middle), direction * _phases[_blockCount - 1], 0);
}

} // namespace dsp
