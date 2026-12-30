// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "bitstream/ConvolutionalCode.hpp"

#include <algorithm>
#include <cassert>

namespace bitstream
{

ConvolutionalCode::ConvolutionalCode(uint8_t firstGenerator, uint8_t secondGenerator, std::span<const Places> places)
	: _firstGenerator(firstGenerator), _secondGenerator(secondGenerator), _places(places.begin(), places.end())
{
	for (const Places& bit : places)
		_sentBits = std::max(_sentBits, static_cast<size_t>(std::max(bit.first, bit.second) + 1));
}

// Up to 8 bytes as a number, the first one highest
static uint64_t LoadPackedBits(std::span<const uint8_t> bytes)
{
	uint64_t word = 0;
	for (size_t i = 0; i < sizeof(word); ++i)
		word = word << 8 | (i < bytes.size() ? bytes[i] : 0);
	return word;
}

static void StorePackedBits(uint64_t word, std::span<uint8_t> bytes)
{
	for (uint8_t& byte : bytes.first(std::min(bytes.size(), sizeof(word))))
	{
		byte = static_cast<uint8_t>(word >> 56);
		word <<= 8;
	}
}

void ConvolutionalCode::Encode(std::span<const uint8_t> bits, int state, std::span<uint8_t> first,
	std::span<uint8_t> second) const
{
	assert(first.size() == bits.size() && second.size() == bits.size());
	uint64_t before = static_cast<uint64_t>(state);
	for (size_t i = 0; i < bits.size(); i += sizeof(uint64_t))
	{
		const uint64_t word = LoadPackedBits(bits.subspan(i));
		const auto encode = [word, before](uint8_t generator)
		{
			uint64_t coded = 0;
			for (int delay = 0; delay <= kMemory; ++delay)
			{
				if ((generator >> (kMemory - delay) & 1) != 0)
					coded ^= delay == 0 ? word : word >> delay | before << (64 - delay);
			}
			return coded;
		};
		StorePackedBits(encode(_firstGenerator), first.subspan(i));
		StorePackedBits(encode(_secondGenerator), second.subspan(i));
		before = word;
	}
}

void ConvolutionalCode::Depuncture(std::span<const int16_t> received, size_t shift, std::span<int16_t> first,
	std::span<int16_t> second) const
{
	assert(first.size() == second.size() && shift < PeriodBits());
	assert(received.size() >= (shift + first.size() + PeriodBits() - 1) / PeriodBits() * PeriodSentBits());
	const int16_t* period = received.data();
	size_t place = shift;
	for (size_t i = 0; i < first.size(); ++i)
	{
		const Places& bit = _places[place];
		first[i] = bit.first == Places::kNotSent ? int16_t{0} : period[bit.first];
		second[i] = bit.second == Places::kNotSent ? int16_t{0} : period[bit.second];
		if (++place == _places.size())
		{
			place = 0;
			period += _sentBits;
		}
	}
}

} // namespace bitstream
