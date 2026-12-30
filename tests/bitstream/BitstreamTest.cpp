// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "bitstream/BrokenFrameDecoder.hpp"
#include "bitstream/CcsdsFrameDecoder.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "bitstream/Randomizer.hpp"
#include "bitstream/ReedSolomon.hpp"
#include "bitstream/ViterbiDecoder.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <random>
#include <ranges>
#include <vector>

// tests/test_bitstream.py compares every routine with its reference

using bitstream::ConvolutionalCode;
using bitstream::ReedSolomon;
using bitstream::ViterbiDecoder;

constexpr std::array<ConvolutionalCode::Places, 1> kNoPuncturing = {{{0, 1}}};

static std::vector<uint8_t> RandomBytes(size_t count, uint32_t seed)
{
	std::minstd_rand random(seed);
	std::vector<uint8_t> bytes(count);
	std::ranges::generate(bytes, [&] { return static_cast<uint8_t>(random() >> 8); });
	return bytes;
}

// Soft bits of a strong signal in which one of every so many is wrong
static std::vector<int16_t> ToSoftBits(std::span<const uint8_t> coded, size_t wrongEvery)
{
	std::vector<int16_t> soft(8 * coded.size());
	for (size_t i = 0; i < soft.size(); ++i)
	{
		const bool isOne = (coded[i / 8] >> (7 - i % 8) & 1) != 0;
		const bool isWrong = i % wrongEvery == wrongEvery - 1;
		soft[i] = isOne != isWrong ? -bitstream::SoftBits::kMost : bitstream::SoftBits::kMost;
	}
	return soft;
}

TEST(ViterbiDecodesMillionsOfBitsInOneStretchWithoutAllocating)
{
	const ConvolutionalCode code(0171, 0133, kNoPuncturing);
	const std::vector<uint8_t> sent = RandomBytes(500'000, 1);
	std::vector<uint8_t> first(sent.size());
	std::vector<uint8_t> second(sent.size());
	code.Encode(sent, 0, first, second);
	const std::vector<int16_t> firstSoft = ToSoftBits(first, 29);
	const std::vector<int16_t> secondSoft = ToSoftBits(second, 31);
	ViterbiDecoder decoder(code, firstSoft.size());
	std::vector<uint8_t> decoded(sent.size());
	const uint64_t before = test::AllocationCount();
	const int64_t fit = decoder.Decode({firstSoft, secondSoft}, {.first = 0}, {}, decoded);
	CHECK_EQUAL(test::AllocationCount(), before);
	CHECK(decoded == sent);
	const int64_t count = static_cast<int64_t>(firstSoft.size());
	CHECK_EQUAL(fit, bitstream::SoftBits::kMost * (2 * count - 2 * (count / 29) - 2 * (count / 31)));
}

TEST(ViterbiDecoderKeepsNothingFromTheStretchBefore)
{
	const ConvolutionalCode code(0171, 0133, kNoPuncturing);
	const std::vector<uint8_t> sent = RandomBytes(1000, 2);
	std::vector<uint8_t> first(sent.size());
	std::vector<uint8_t> second(sent.size());
	code.Encode(sent, 17, first, second);
	const std::vector<int16_t> firstSoft = ToSoftBits(first, 7);
	const std::vector<int16_t> secondSoft = ToSoftBits(second, 11);
	const bitstream::SoftBits soft = {firstSoft, secondSoft};
	ViterbiDecoder decoder(code, soft.Count());
	std::vector<uint8_t> decoded(sent.size());
	const int64_t fit = decoder.Decode(soft, {.first = 17}, {}, decoded);
	std::vector<uint8_t> other(100);
	decoder.Decode(soft.Part(300, 800), {}, {}, other);
	std::vector<uint8_t> again(sent.size());
	CHECK_EQUAL(decoder.Decode(soft, {.first = 17}, {}, again), fit);
	CHECK(again == decoded);
}

// Zeros are a codeword of every code
TEST(ReedSolomonCorrectsAsMuchAsItCanWithoutAllocating)
{
	const ReedSolomon code(ReedSolomon::kCcsds);
	std::minstd_rand random(3);
	std::array<uint8_t, ReedSolomon::kCodewordBytes> places;
	std::iota(places.begin(), places.end(), uint8_t{0});
	int wrong = 0;
	const uint64_t before = test::AllocationCount();
	for (size_t round = 0; round < 1000; ++round)
	{
		std::ranges::shuffle(places, random);
		const size_t erasures = round % 33;
		const size_t errors = (32 - erasures) / 2;
		std::array<uint8_t, ReedSolomon::kCodewordBytes> codeword{};
		for (size_t i = 0; i < erasures + errors; ++i)
			codeword[places[i]] = static_cast<uint8_t>(1 + random() % 255);
		const int corrected = code.Correct(codeword, std::span(places).first(erasures));
		const bool isRight = std::ranges::all_of(codeword, [](uint8_t byte) { return byte == 0; });
		wrong += corrected == static_cast<int>(erasures + errors) && isRight ? 0 : 1;
	}
	CHECK_EQUAL(test::AllocationCount(), before);
	CHECK_EQUAL(wrong, 0);
}

TEST(ReedSolomonLeavesACodewordWithTooManyErrorsAsItIs)
{
	const ReedSolomon code(ReedSolomon::kCcsds);
	std::minstd_rand random(4);
	for (const size_t errors : {17, 18, 20, 40, 100, 255})
	{
		std::array<uint8_t, ReedSolomon::kCodewordBytes> codeword{};
		for (size_t i = 0; i < errors; ++i)
			codeword[i * 7 % codeword.size()] = static_cast<uint8_t>(1 + random() % 255);
		const std::array<uint8_t, ReedSolomon::kCodewordBytes> received = codeword;
		CHECK_EQUAL(code.Correct(codeword, {}), -1);
		CHECK(codeword == received);
	}
}

// A frame whose codewords are all zeros
TEST(FrameIsDecodedWithoutAllocating)
{
	const ConvolutionalCode code(0171, 0133, kNoPuncturing);
	bitstream::CcsdsFrameDecoder decoder(code, 4);
	std::vector<uint8_t> sent(decoder.FrameBytes());
	std::ranges::copy(bitstream::CcsdsFrameDecoder::kMarker, sent.begin());
	std::vector<uint8_t> first(sent.size() + 4);
	std::vector<uint8_t> second(sent.size() + 4);
	std::vector<uint8_t> frame(sent.size());
	decoder.Encode(sent, first, second);
	std::vector<int16_t> firstSoft = ToSoftBits(first, 37);
	const std::vector<int16_t> secondSoft = ToSoftBits(second, 41);
	std::fill(firstSoft.begin() + 32, firstSoft.begin() + 432, int16_t{-1}); // more than Viterbi can correct
	const uint64_t before = test::AllocationCount();
	const bitstream::CcsdsFrameDecoder::Result result = decoder.Decode({firstSoft, secondSoft}, {}, frame);
	CHECK(decoder.Decode({secondSoft, firstSoft}, {}, frame).corrected[0] == bitstream::CcsdsFrameDecoder::kFailed);
	const bitstream::CcsdsFrameDecoder::Result again = decoder.Decode({firstSoft, secondSoft}, {}, frame);
	CHECK_EQUAL(test::AllocationCount(), before);
	CHECK(result.isGood && again.isGood);
	CHECK(frame == sent);
	CHECK_EQUAL(result.receivedBits, 2 * (8160 + 6));
	CHECK_EQUAL(again.wrongBits, result.wrongBits);
	CHECK(again.corrected == result.corrected);
	CHECK(std::ranges::all_of(result.corrected, [](int bytes) { return bytes >= -1 && bytes <= 16; }));
}

// Two frames of zeros. Before the break, the one row is right, and after it the other.
TEST(BrokenFramesAreDecodedWithoutAllocating)
{
	constexpr size_t kMissing = 100;
	constexpr size_t kBreak = 5'000;
	const ConvolutionalCode code(0171, 0133, kNoPuncturing);
	bitstream::CcsdsFrameDecoder encoder(code, 4);
	std::vector<uint8_t> sent(encoder.FrameBytes());
	std::ranges::copy(bitstream::CcsdsFrameDecoder::kMarker, sent.begin());
	std::vector<uint8_t> first(sent.size() + 4);
	std::vector<uint8_t> second(sent.size() + 4);
	encoder.Encode(sent, first, second);
	const auto makeRow = [&](const std::vector<uint8_t>& coded, int amplitude)
	{
		// The marker after the first frame is the one before the second
		const std::vector<int16_t> one = ToSoftBits(coded, amplitude);
		std::vector<int16_t> row(one.begin(), one.end() - 32);
		row.insert(row.end(), one.begin(), one.end());
		return row;
	};
	const std::vector<int16_t> firstRow = makeRow(first, 37);
	const std::vector<int16_t> secondRow = makeRow(second, 41);
	const size_t received = firstRow.size() - kMissing;
	std::minstd_rand random(9);
	const auto randomSign = [&random] { return random() / 7 % 2 == 0 ? 1 : -1; };
	const auto beforeBreak = [&](const std::vector<int16_t>& row)
	{
		std::vector<int16_t> part(row.begin(), row.begin() + static_cast<ptrdiff_t>(received));
		for (size_t i = kBreak; i < received; ++i)
			part[i] = static_cast<int16_t>(part[i] * randomSign());
		return part;
	};
	const auto afterBreak = [&](const std::vector<int16_t>& row)
	{
		std::vector<int16_t> part(row.begin() + kMissing, row.end());
		for (size_t i = 0; i < kBreak; ++i)
			part[i] = static_cast<int16_t>(part[i] * randomSign());
		return part;
	};
	const std::vector<int16_t> firstBefore = beforeBreak(firstRow);
	const std::vector<int16_t> secondBefore = beforeBreak(secondRow);
	const std::vector<int16_t> firstAfter = afterBreak(firstRow);
	const std::vector<int16_t> secondAfter = afterBreak(secondRow);

	bitstream::BrokenFrameDecoder decoder(code, 4, 2);
	std::array<std::vector<uint8_t>, 2> frames;
	frames.fill(std::vector<uint8_t>(sent.size()));
	const uint64_t before = test::AllocationCount();
	decoder.Begin({firstBefore, secondBefore}, {firstAfter, secondAfter}, 2);
	const bool isFirstGood = decoder.Decode(0, frames[0]).isGood;
	const size_t place = decoder.BreakPlace();
	const bool isSecondGood = decoder.Decode(1, frames[1]).isGood;
	CHECK_EQUAL(test::AllocationCount(), before);
	CHECK(isFirstGood && isSecondGood);
	CHECK(place + 4 >= kBreak && place <= kBreak + 4);
	CHECK(frames[0] == sent && frames[1] == sent);
}

TEST(BytesOfAFrameAreCorrectedWithoutTheirSoftBits)
{
	const ConvolutionalCode code(0171, 0133, kNoPuncturing);
	bitstream::CcsdsFrameDecoder decoder(code, 4);
	std::vector<uint8_t> frame(decoder.FrameBytes());
	bitstream::Randomizer(0x1a9).Apply(std::span(frame).subspan(4));
	std::vector<uint8_t> damaged = frame;
	std::fill_n(damaged.begin() + 200, 64, uint8_t{0}); // 16 in each codeword
	CHECK(decoder.Correct(damaged, {}));
	CHECK(std::ranges::equal(std::span(damaged).first(4), bitstream::CcsdsFrameDecoder::kMarker));
	CHECK(std::ranges::all_of(damaged | std::views::drop(4), [](uint8_t byte) { return byte == 0; }));
	damaged = frame;
	std::fill_n(damaged.begin() + 200, 96, uint8_t{0x55});
	CHECK(!decoder.Correct(damaged, {}));
	damaged = frame;
	std::fill_n(damaged.begin() + 200, 96, uint8_t{0x55});
	CHECK(decoder.Correct(damaged, {.first = 200, .count = 96}));
}

TEST(RandomizerRemovesItself)
{
	const bitstream::Randomizer randomizer(0x1a9);
	const std::vector<uint8_t> data = RandomBytes(1020, 5);
	std::vector<uint8_t> bytes = data;
	randomizer.Apply(bytes);
	CHECK(bytes != data);
	CHECK_EQUAL(bytes[1] ^ data[1], 0x48);
	randomizer.Apply(bytes);
	CHECK(bytes == data);
}
