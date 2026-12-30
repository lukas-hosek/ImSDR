// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "bitstream/Randomizer.hpp"

#include <bit>

namespace bitstream
{

Randomizer::Randomizer(int polynomial)
{
	unsigned next = 0xff; // the next 8 bits, the first one lowest
	for (uint8_t& byte : _sequence)
	{
		unsigned bits = 0;
		for (int i = 0; i < 8; ++i)
		{
			bits = bits << 1 | (next & 1);
			const unsigned sum = static_cast<unsigned>(std::popcount(next & static_cast<unsigned>(polynomial))) & 1;
			next = next >> 1 | sum << 7;
		}
		byte = static_cast<uint8_t>(bits);
	}
}

void Randomizer::Apply(std::span<uint8_t> bytes) const
{
	size_t place = 0;
	for (uint8_t& byte : bytes)
	{
		byte ^= _sequence[place];
		place = place + 1 == _sequence.size() ? 0 : place + 1;
	}
}

} // namespace bitstream
