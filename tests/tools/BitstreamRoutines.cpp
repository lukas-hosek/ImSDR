// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "tools/BitstreamRoutines.hpp"

#include "bitstream/BrokenFrameDecoder.hpp"
#include "bitstream/CcsdsFrameDecoder.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "bitstream/Randomizer.hpp"
#include "bitstream/ReedSolomon.hpp"
#include "bitstream/ViterbiDecoder.hpp"

#include <array>
#include <sstream>

namespace tools
{

static bitstream::ConvolutionalCode ParseCode(const Arguments& arguments)
{
	std::vector<bitstream::ConvolutionalCode::Places> places;
	std::istringstream text(arguments.Text("places"));
	bitstream::ConvolutionalCode::Places bit;
	for (char separator = 0; text >> bit.first >> separator >> bit.second; text >> separator)
		places.push_back(bit);
	const auto generator = [&](const char* name) { return static_cast<uint8_t>(arguments.Integer(name)); };
	return {generator("first"), generator("second"), places};
}

void EncodeConvolutional(const Arguments& arguments)
{
	const std::vector<uint8_t> bits = ReadAll<uint8_t>();
	std::vector<uint8_t> first(bits.size());
	std::vector<uint8_t> second(bits.size());
	ParseCode(arguments).Encode(bits, arguments.Integer("state"), first, second);
	WriteBlock<uint8_t>(first);
	WriteBlock<uint8_t>(second);
}

void Depuncture(const Arguments& arguments)
{
	const std::vector<int16_t> received = ReadAll<int16_t>();
	const size_t count = static_cast<size_t>(arguments.Integer("count"));
	std::vector<int16_t> first(count);
	std::vector<int16_t> second(count);
	ParseCode(arguments).Depuncture(received, static_cast<size_t>(arguments.Integer("shift")), first, second);
	WriteBlock<int16_t>(first);
	WriteBlock<int16_t>(second);
}

void DecodeViterbi(const Arguments& arguments)
{
	const std::vector<int16_t> all = ReadAll<int16_t>();
	const size_t count = static_cast<size_t>(arguments.Integer("count"));
	const std::span<const int16_t> rows = all;
	std::vector<uint8_t> mask((count + 7) / 8);
	std::vector<uint8_t> values(mask.size());
	bool hasKnownBits = false;
	for (size_t i = 0; i < count; ++i)
	{
		const int16_t bit = rows[2 * count + i];
		if (bit < 0)
			continue;
		hasKnownBits = true;
		mask[i / 8] |= static_cast<uint8_t>(0x80 >> i % 8);
		values[i / 8] |= static_cast<uint8_t>(bit << (7 - i % 8));
	}
	bitstream::ViterbiDecoder decoder(ParseCode(arguments), count);
	std::vector<uint8_t> bits(mask.size());
	const bitstream::ViterbiDecoder::KnownBits known = {mask, values};
	const int64_t fit = decoder.Decode({rows.first(count), rows.subspan(count, count)},
		{.first = arguments.Integer("start"), .last = arguments.Integer("end")},
		hasKnownBits ? known : bitstream::ViterbiDecoder::KnownBits(), bits);
	WriteBlock<uint8_t>(bits);
	WriteBlock<int64_t>(std::array{fit});
}

void CorrectReedSolomon(const Arguments& arguments)
{
	bitstream::ReedSolomon::Parameters parameters = {
		.fieldPolynomial = arguments.Integer("polynomial"),
		.firstRoot = arguments.Integer("first_root"),
		.rootStep = arguments.Integer("root_step"),
		.checkBytes = static_cast<size_t>(arguments.Integer("checks")),
	};
	if (arguments.Integer("dual") != 0)
		parameters.sentAs = bitstream::ReedSolomon::kCcsds.sentAs;
	const bitstream::ReedSolomon code(parameters);
	constexpr size_t kBytes = bitstream::ReedSolomon::kCodewordBytes;
	for (auto block = ReadBlock<uint8_t>(2 * kBytes); !block.empty(); block = ReadBlock<uint8_t>(2 * kBytes))
	{
		std::vector<uint8_t> erased;
		for (size_t i = 0; i < kBytes; ++i)
		{
			if (block[kBytes + i] != 0)
				erased.push_back(static_cast<uint8_t>(i));
		}
		const std::span<uint8_t, kBytes> codeword = std::span(block).first<kBytes>();
		block[kBytes] = static_cast<uint8_t>(code.Correct(codeword, erased));
		WriteBlock<uint8_t>(std::span(block).first(kBytes + 1));
	}
}

void Randomize(const Arguments& arguments)
{
	std::vector<uint8_t> bytes = ReadAll<uint8_t>();
	bitstream::Randomizer(arguments.Integer("polynomial")).Apply(bytes);
	WriteBlock<uint8_t>(bytes);
}

static void WriteResult(const bitstream::CcsdsFrameDecoder::Result& result, size_t codewords,
	std::span<const uint8_t> frame)
{
	WriteBlock<int32_t>(std::array{result.isGood ? 1 : 0});
	WriteBlock<int32_t>(std::span(result.corrected).first(codewords));
	WriteBlock<int32_t>(std::array{result.wrongBits, result.receivedBits});
	WriteBlock<uint8_t>(frame);
}

void DecodeCcsdsFrames(const Arguments& arguments)
{
	const size_t codewords = static_cast<size_t>(arguments.Integer("codewords"));
	bitstream::CcsdsFrameDecoder decoder(ParseCode(arguments), codewords);
	const size_t rowBits = decoder.FrameBits() + bitstream::CcsdsFrameDecoder::kMarkerBits;
	std::vector<uint8_t> frame(decoder.FrameBytes());
	const size_t blockLength = 2 * rowBits + 2;
	for (auto block = ReadBlock<int16_t>(blockLength); !block.empty(); block = ReadBlock<int16_t>(blockLength))
	{
		const std::span<const int16_t> rows = block;
		const bitstream::CcsdsFrameDecoder::ByteRange missing = {
			.first = static_cast<size_t>(rows[2 * rowBits]),
			.count = static_cast<size_t>(rows[2 * rowBits + 1]),
		};
		const bitstream::CcsdsFrameDecoder::Result result =
			decoder.Decode({rows.first(rowBits), rows.subspan(rowBits, rowBits)}, missing, frame);
		WriteResult(result, codewords, frame);
	}
}

void DecodeBrokenFrames(const Arguments& arguments)
{
	const std::vector<int16_t> all = ReadAll<int16_t>();
	const size_t bits = all.size() / 4;
	const auto row = [&](size_t number) { return std::span(all).subspan(number * bits, bits); };
	const size_t codewords = static_cast<size_t>(arguments.Integer("codewords"));
	const size_t frames = static_cast<size_t>(arguments.Integer("frames"));
	bitstream::BrokenFrameDecoder decoder(ParseCode(arguments), codewords, frames);
	std::vector<uint8_t> frame(4 + codewords * bitstream::ReedSolomon::kCodewordBytes);
	decoder.Begin({row(0), row(1)}, {row(2), row(3)}, frames);
	for (size_t number = 0; number < frames; ++number)
	{
		WriteResult(decoder.Decode(number, frame), codewords, frame);
		WriteBlock<int32_t>(std::array{static_cast<int32_t>(decoder.BreakPlace())});
	}
}

} // namespace tools
