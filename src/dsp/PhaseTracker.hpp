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
	// Turns symbols, as many as were measured, back by the phase that was measured, so that they stand still
	void TurnBack(std::span<std::complex<float>> symbols) const { Process<false>(symbols); }
	// Replaces each symbol of QPSK by the one that was most likely sent, 1 or -1 plus i or -i, turned like the signal
	void Decide(std::span<std::complex<float>> symbols) const { Process<true>(symbols); }

private:
	std::complex<double> AddPowers(std::span<const std::complex<float>> block) const;
	template <bool kDecides>
	void Process(std::span<std::complex<float>> symbols) const;
	template <bool kDecides>
	void ProcessPart(std::span<std::complex<float>> symbols, double phase, double step) const;

	int _power;
	size_t _blockSymbols;
	size_t _reach;
	size_t _blockCount = 0;
	std::vector<std::complex<double>> _sums; // of all symbols' powers before each block
	std::vector<double> _phases; // in the middle of each block, in radians
	std::vector<float> _offsets; // of symbols from the middle between two blocks
};

} // namespace dsp
