// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace bitstream
{

// A convolutional code of rate 1/2 and constraint length 7, the usual one of satellites, of whose bits some may be left
// out (punctured). Bits of data are packed into bytes, the first one highest.
class ConvolutionalCode final
{
public:
	static constexpr int kMemory = 6; // how many earlier bits have a say in the coded ones
	static constexpr int kStateCount = 1 << kMemory;

	// For one bit of data: which of the bits that are sent for a period its two coded ones are, or kNotSent
	struct Places
	{
		static constexpr int kNotSent = -1;

		int first = kNotSent;
		int second = kNotSent;
	};

	// The generators have the newest bit highest, as they are usually written: 0171 and 0133. places: for each bit of a
	// period of the puncturing.
	ConvolutionalCode(uint8_t firstGenerator, uint8_t secondGenerator, std::span<const Places> places);

	uint8_t FirstGenerator() const { return _firstGenerator; }
	uint8_t SecondGenerator() const { return _secondGenerator; }
	size_t PeriodBits() const { return _places.size(); } // of data
	size_t PeriodSentBits() const { return _sentBits; }

	// The two coded bits of every bit, packed as well, without leaving any out. state: the 6 bits before the first one,
	// the newest lowest. All three have the same number of bytes.
	void Encode(std::span<const uint8_t> bits, int state, std::span<uint8_t> first, std::span<uint8_t> second) const;

	// Puts what was received into its places, and 0 where nothing was sent. received begins with a period, and the
	// first result is for bit number shift of it.
	void Depuncture(std::span<const int16_t> received, size_t shift, std::span<int16_t> first,
		std::span<int16_t> second) const;

private:
	uint8_t _firstGenerator;
	uint8_t _secondGenerator;
	std::vector<Places> _places;
	size_t _sentBits = 0;
};

} // namespace bitstream
