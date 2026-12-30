// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace dsp
{

// Follows the phase of BPSK or QPSK symbols, which it takes from the symbols before and after each one. What remains
// unknown is by how many half or quarter turns the signal is turned.
class PhaseTracker final
{
public:
	// The blocks around one that count for its phase, besides itself
	struct Sides
	{
		bool before = true;
		bool after = true;
	};

	// power: 2 or 4, for as many phases. The phase is measured in blocks of so many symbols, each together with those
	// of reach blocks on either side.
	PhaseTracker(int power, size_t blockSymbols, size_t reach, size_t maxSymbols);

	void Measure(std::span<const std::complex<float>> symbols, Sides sides);
	// Turns symbols, as many as were measured, by the phase that was measured: back, so that they stand still, or again
	void TurnBack(std::span<std::complex<float>> symbols) const { Turn(symbols, -1); }
	void TurnAgain(std::span<std::complex<float>> symbols) const { Turn(symbols, 1); }

private:
	std::complex<double> AddPowers(std::span<const std::complex<float>> block) const;
	void Turn(std::span<std::complex<float>> symbols, double direction) const;

	int _power;
	size_t _blockSymbols;
	size_t _reach;
	size_t _blockCount = 0;
	std::vector<std::complex<double>> _sums; // of all symbols' powers before each block
	std::vector<double> _phases; // in the middle of each block, in radians
};

} // namespace dsp
