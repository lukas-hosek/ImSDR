// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace test
{

// The signal of an FM broadcast station at 0 Hz: a tone on the left channel only, the pilot tone, and RDS with the
// station's name and a radio text. Simpler than the standard's, but close enough for a receiver.
class BroadcastStation final
{
public:
	static constexpr double kLeftTone = 1000;

	BroadcastStation(double sampleRate, uint16_t programId, std::string_view stationName, std::string_view radioText)
		: _sampleRate(sampleRate)
	{
		std::vector<std::array<uint16_t, 4>> groups;
		// Groups 0A, one for each two characters of the name
		for (uint16_t segment = 0; segment < 4; ++segment)
			groups.push_back({programId, segment, 0xE0CD, TwoCharacters(stationName, 2 * segment)});
		// Groups 2A, one for each four characters of the text, which ends with a carriage return
		const std::string text = std::string(radioText) + '\r';
		for (uint16_t segment = 0; 4u * segment < text.size(); ++segment)
		{
			groups.push_back({programId, static_cast<uint16_t>(0x2000 | segment), TwoCharacters(text, 4u * segment),
				TwoCharacters(text, 4u * segment + 2)});
		}
		std::vector<uint8_t> bits;
		for (const std::array<uint16_t, 4>& blocks : groups)
		{
			for (size_t block = 0; block < blocks.size(); ++block)
			{
				const uint32_t word = static_cast<uint32_t>(blocks[block]) << 10
					| (CheckWord(blocks[block]) ^ kOffsetWords[block]);
				for (int bit = 25; bit >= 0; --bit)
					bits.push_back(static_cast<uint8_t>(word >> bit & 1));
			}
		}
		// Sent as the difference to the bit before. Twice, as an odd number of ones flips every other round.
		uint8_t coded = 0;
		for (int round = 0; round < 2; ++round)
		{
			for (const uint8_t bit : bits)
			{
				coded ^= bit;
				_coded.push_back(coded);
			}
		}
	}

	std::complex<float> NextSample()
	{
		const double time = static_cast<double>(_sampleCount++) / _sampleRate;
		const double pilot = 2 * std::numbers::pi * 19'000 * time;
		const double left = std::sin(2 * std::numbers::pi * kLeftTone * time);
		// Each bit is two chips of opposite sign
		const double bits = time * kBitRate;
		const auto bit = static_cast<size_t>(bits) % _coded.size();
		const bool isFirstHalf = bits - std::floor(bits) < 0.5;
		const double rds = (_coded[bit] != 0) == isFirstHalf ? 1 : -1;
		const double multiplex = 0.8 * (left / 2 + left / 2 * std::sin(2 * pilot)) + 0.09 * std::sin(pilot)
			+ 0.05 * rds * std::sin(3 * pilot);
		_phase = std::remainder(_phase + 2 * std::numbers::pi * 75'000 * multiplex / _sampleRate, 2 * std::numbers::pi);
		return std::polar(1.0f, static_cast<float>(_phase));
	}

private:
	static constexpr double kBitRate = 1'187.5;
	static constexpr std::array<uint32_t, 4> kOffsetWords = {0x0FC, 0x198, 0x168, 0x1B4};

	// Padded with spaces
	static uint16_t TwoCharacters(std::string_view text, size_t first)
	{
		const auto at = [text](size_t index) { return static_cast<uint8_t>(index < text.size() ? text[index] : ' '); };
		return static_cast<uint16_t>(at(first) << 8 | at(first + 1));
	}

	static uint32_t CheckWord(uint16_t information)
	{
		uint32_t remainder = static_cast<uint32_t>(information) << 10;
		for (int bit = 25; bit >= 10; --bit)
		{
			if ((remainder & (1u << bit)) != 0)
				remainder ^= 0x5B9u << (bit - 10);
		}
		return remainder;
	}

	double _sampleRate;
	uint64_t _sampleCount = 0;
	double _phase = 0;
	std::vector<uint8_t> _coded;
};

} // namespace test
