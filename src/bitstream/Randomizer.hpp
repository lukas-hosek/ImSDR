// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace bitstream
{

// The sequence of bits that a sender adds to its data, so that the signal has enough changes whatever the data is.
// Adding it once more removes it.
class Randomizer final
{
public:
	// Of degree 8, with bit k for x^k. The sequence begins with 8 ones.
	explicit Randomizer(int polynomial);

	// Begins at the start of the sequence
	void Apply(std::span<uint8_t> bytes) const;

private:
	std::array<uint8_t, 255> _sequence; // then it repeats
};

} // namespace bitstream
