// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/RdsDecoder.hpp"
#include "support/Test.hpp"

#include <initializer_list>
#include <cstdint>
#include <span>

TEST(RdsCharactersBecomeUtf8)
{
	const auto convert = [](std::initializer_list<uint8_t> characters)
	{
		return dsp::RdsToUtf8(std::span(characters.begin(), characters.size()));
	};
	CHECK_EQUAL(convert({'R', 'a', 'd', 'i', 'o', ' ', '1'}), "Radio 1");
	CHECK_EQUAL(convert({}), "");
	// RDS's own table, which differs from ASCII in a few places
	CHECK_EQUAL(convert({0x24, 0x5E, 0x60, 0x7E}), "¤―‖¯");
	CHECK_EQUAL(convert({0x80, 0x8D, 0x91, 0xA9, 0xCB, 0xD7, 0xEF}), "áßä€ČÖð");
	// Characters that aren't in the table, such as the end of the text, are spaces
	CHECK_EQUAL(convert({'A', 0x0D, 0x00, 0x7F, 0xFF, 'B'}), "A    B");
}
