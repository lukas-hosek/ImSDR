// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "bitstream/BrokenFrameDecoder.hpp"

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <utility>

namespace bitstream
{

using base::Shorts16;

constexpr size_t kMarkerBits = CcsdsFrameDecoder::kMarkerBits;
constexpr size_t kMarkerBytes = CcsdsFrameDecoder::kMarkerBytes;
constexpr size_t kTailBits = ConvolutionalCode::kMemory; // of the marker after the last frame, which is known
// Reed-Solomon corrects 64 wrong bytes in a row, so one break of so many bytes will do
constexpr size_t kTriedBytes = 32;
// A few missing bytes are corrected like wrong ones, which costs no more than telling where they are
constexpr size_t kMostUnmarkedBits = 16;
constexpr size_t kDoubtfulBits = 4; // on both sides of the break, as its place isn't found exactly
// So many more bits have to contradict a frame than the same one rotated until it is clear which is right. At 4 dB,
// noise makes the wrong one look so much better only at 6 sigma.
constexpr int64_t kClearBits = 4;

// Of the bits of which something was received
static int64_t MeanLevel(const SoftBits& received)
{
	int64_t sum = 0;
	int64_t count = 0;
	for (const std::span<const int16_t> bits : {received.first, received.second})
	{
		for (const int soft : bits)
		{
			sum += std::abs(soft);
			count += soft != 0 ? 1 : 0;
		}
	}
	return sum / std::max<int64_t>(count, 1);
}

BrokenFrameDecoder::BrokenFrameDecoder(const ConvolutionalCode& code, size_t codewords, size_t maxFrames)
	: _code(code), _viterbi(code, maxFrames * 8 * (kMarkerBytes + codewords * ReedSolomon::kCodewordBytes) + 8),
	  _frameDecoder(code, codewords)
{
	const size_t bytes = maxFrames * _frameDecoder.FrameBytes() + 1;
	_decodedBefore.Reset(bytes);
	_decodedAfter.Reset(bytes);
	for (size_t side = 0; side < 2; ++side)
	{
		_firstCoded.at(side).Reset(bytes + kMarkerBytes);
		_secondCoded.at(side).Reset(bytes + kMarkerBytes);
	}
	_shifted.Reset(_frameDecoder.FrameBytes());
	_rotated.Reset(_frameDecoder.FrameBytes());
	_bestRotated.Reset(_frameDecoder.FrameBytes());
	_firstSoft.Reset(_frameDecoder.FrameBits() + kMarkerBits);
	_secondSoft.Reset(_firstSoft.Size());
}

// Both sides are decoded beyond the break, up to the other end. There they have the wrong timing, and what comes out
// fits to nothing.
void BrokenFrameDecoder::Begin(const SoftBits& before, const SoftBits& after, size_t frameCount)
{
	assert(before.Count() == after.Count() && before.Count() > kMarkerBits);
	_before = before;
	_after = after;
	_received = before.Count() - kMarkerBits;
	assert(_received <= frameCount * _frameDecoder.FrameBits());
	_missing = frameCount * _frameDecoder.FrameBits() - _received;

	const size_t count = _received + kTailBits;
	const size_t bytes = (count + 7) / 8;
	const std::span<uint8_t> decodedBefore = _decodedBefore.Span().first(bytes);
	const std::span<uint8_t> decodedAfter = _decodedAfter.Span().first(bytes);
	std::ranges::copy(CcsdsFrameDecoder::kMarker, _decodedBefore.Data());
	if (count > kMarkerBits)
	{
		_viterbi.Decode(before.Part(kMarkerBits, count - kMarkerBits),
			{.first = CcsdsFrameDecoder::kMarker.back() & (ConvolutionalCode::kStateCount - 1)}, {},
			decodedBefore.subspan(kMarkerBytes));
	}
	_viterbi.Decode(after.Part(0, count), {.last = CcsdsFrameDecoder::kMarker.front() >> (8 - kTailBits)}, {},
		decodedAfter);

	const auto encode = [&](std::span<const uint8_t> decoded, size_t side)
	{
		const std::span<uint8_t> first = _firstCoded.at(side).Span().first(bytes);
		const std::span<uint8_t> second = _secondCoded.at(side).Span().first(bytes);
		_code.Encode(decoded, 0, first, second);
		return CodedSide{.first = first, .second = second, .end = count};
	};
	_likelyBreak = FindBreak({.before = encode(decodedBefore, 0), .after = encode(decodedAfter, 1)});
}

BrokenFrameDecoder::BitFit BrokenFrameDecoder::FitOf(const SoftBits& received, const CodedSide& side, size_t bit)
{
	const size_t coded = static_cast<size_t>(static_cast<ptrdiff_t>(bit) + side.offset);
	if (coded < side.begin || coded >= side.end)
		return {};
	BitFit fit = {.isKnown = true};
	const auto add = [coded, &fit](int soft, std::span<const uint8_t> bits)
	{
		fit.level += std::abs(soft);
		fit.contradiction += std::max((bits[coded / 8] >> (7 - coded % 8) & 1) != 0 ? soft : -soft, 0);
	};
	add(received.first[bit], side.first);
	add(received.second[bit], side.second);
	return fit;
}

// Of a frame that has the bits missing somewhere, and of the markers beside it
BrokenFrameDecoder::CodedSides BrokenFrameDecoder::EncodeSides(size_t number, std::span<const uint8_t> frame,
	size_t buffer)
{
	const std::span<uint8_t> first = _firstCoded.at(buffer).Span().first(frame.size() + kMarkerBytes);
	const std::span<uint8_t> second = _secondCoded.at(buffer).Span().first(frame.size() + kMarkerBytes);
	_frameDecoder.Encode(frame, first, second);
	const size_t frameBits = _frameDecoder.FrameBits();
	const CodedSide before = {.first = first, .second = second, .offset = -static_cast<ptrdiff_t>(number * frameBits),
		.begin = ConvolutionalCode::kMemory, .end = frameBits + kMarkerBits};
	CodedSide after = before;
	after.offset += static_cast<ptrdiff_t>(_missing);
	return {.before = before, .after = after};
}

// Up to the break, the one side fits better, and from there on the other. Returns how many bits come before it.
size_t BrokenFrameDecoder::FindBreak(const CodedSides& sides) const
{
	int64_t advantage = 0;
	int64_t highest = 0;
	size_t place = 1;
	const auto add = [&](size_t bit, int64_t more)
	{
		advantage += more;
		if (bit > 0 && advantage <= highest)
			return;
		highest = advantage;
		place = bit + 1;
	};
	const auto addOne = [&](size_t bit)
	{
		const BitFit before = FitOf(_before, sides.before, bit);
		const BitFit after = FitOf(_after, sides.after, bit);
		const int64_t levels = before.isKnown && after.isKnown ? before.level - after.level : 0;
		add(bit, 2 * (after.contradiction - before.contradiction) + levels);
	};
	// Where both sides are known, that is only how much better the one agrees than the other
	const auto firstOf = [](const CodedSide& side) { return static_cast<ptrdiff_t>(side.begin) - side.offset; };
	const auto endOf = [](const CodedSide& side) { return static_cast<ptrdiff_t>(side.end) - side.offset; };
	const size_t firstCommon =
		static_cast<size_t>(std::max<ptrdiff_t>({firstOf(sides.before), firstOf(sides.after), 0}));
	const size_t endOfCommon = static_cast<size_t>(
		std::clamp<ptrdiff_t>(std::min(endOf(sides.before), endOf(sides.after)), 0, static_cast<ptrdiff_t>(_received)));
	size_t bit = 0;
	for (; bit < std::min(firstCommon, _received); ++bit)
		addOne(bit);
	for (; bit + Shorts16::kSize <= endOfCommon; bit += Shorts16::kSize)
	{
		std::array<int16_t, Shorts16::kSize> advantages;
		(AgreementsOf(_before, sides.before, bit) - AgreementsOf(_after, sides.after, bit)).Store(advantages.data());
		for (size_t i = 0; i < advantages.size(); ++i)
			add(bit + i, advantages[i]);
	}
	for (; bit < _received; ++bit)
		addOne(bit);
	return place;
}

// Of 16 bits from this one on: how clearly what was received agrees with them, or below 0, contradicts them
base::Shorts16 BrokenFrameDecoder::AgreementsOf(const SoftBits& received, const CodedSide& side, size_t bit)
{
	const size_t coded = static_cast<size_t>(static_cast<ptrdiff_t>(bit) + side.offset);
	const auto agreements = [&](std::span<const int16_t> soft, std::span<const uint8_t> bits)
	{
		const size_t byte = coded / 8;
		const uint32_t three = static_cast<uint32_t>(bits[byte]) << 16 | static_cast<uint32_t>(bits[byte + 1]) << 8
			| (byte + 2 < bits.size() ? bits[byte + 2] : 0u);
		return Shorts16::Load(&soft[bit]).WithSigns(
			Shorts16::SignsOfBits(static_cast<uint16_t>(three >> (8 - coded % 8))));
	};
	return agreements(received.first, side.first) + agreements(received.second, side.second);
}

// Of all that was received, but for what is skipped
int64_t BrokenFrameDecoder::Contradiction(const CodedSides& sides, size_t breakPlace, BitRange skipped) const
{
	int64_t sum = 0;
	for (size_t bit = 0; bit < _received; ++bit)
	{
		if (bit >= skipped.first && bit < skipped.end)
			continue;
		const BitFit fit = bit < breakPlace ? FitOf(_before, sides.before, bit) : FitOf(_after, sides.after, bit);
		sum += fit.contradiction;
	}
	return sum;
}

CcsdsFrameDecoder::Result BrokenFrameDecoder::Decode(size_t number, std::span<uint8_t> frame)
{
	const CcsdsFrameDecoder::Result result = DecodeAndCompare(number, _likelyBreak, frame);
	if (result.isGood)
		return result;
	// Some losses look like nothing but a few other bits, such as one of exactly two symbols. So the break is tried at
	// many places. Where Reed-Solomon can correct the frame, it tells the exact place itself.
	const size_t start = number * _frameDecoder.FrameBits();
	const size_t missingBytes = _missing > kMostUnmarkedBits ? (_missing + 7) / 8 : 0;
	ShiftDecodedAfter(start);
	for (size_t byte = 0; byte <= frame.size() && start + 8 * byte <= _received; byte += kTriedBytes)
	{
		const std::span<const uint8_t> head = _decodedBefore.Span().subspan(start / 8, byte);
		std::ranges::copy(head, frame.begin());
		std::ranges::copy(_shifted.Span().subspan(byte), frame.begin() + std::ssize(head));
		if (!_frameDecoder.Correct(frame, {.first = byte, .count = missingBytes}))
			continue;
		const CcsdsFrameDecoder::Result corrected =
			DecodeAndCompare(number, FindBreak(EncodeSides(number, frame, 0)), frame);
		if (corrected.isGood)
			return corrected;
	}
	return result;
}

// If whole bytes are missing close to one end of a frame, it can be taken for one that has them missing close to the
// other end. All bytes between the two are then out of place by as many, which is a valid frame too, and it contradicts
// what was received only where Reed-Solomon corrects it. So the better one of the two counts, or none if that isn't
// clear.
CcsdsFrameDecoder::Result BrokenFrameDecoder::DecodeAndCompare(size_t number, size_t breakPlace,
	std::span<uint8_t> frame)
{
	CcsdsFrameDecoder::Result result = DecodeWithBreak(number, breakPlace, frame);
	// The puncturing has to be right too. And the number of missing bits can be wrong by one, as it is rounded.
	const size_t step = std::lcm(size_t{8}, _code.PeriodBits());
	const size_t rotation = (_missing + step / 2) / step * step / 8; // in bytes
	const bool isWhole = _missing + 1 >= 8 * rotation && _missing <= 8 * rotation + 1;
	const size_t circle = frame.size() - kMarkerBytes;
	if (!result.isGood || !isWhole || rotation == 0 || rotation >= circle)
		return result;

	const CodedSides sides = EncodeSides(number, frame, 0);
	const size_t place = FindBreak(sides);
	const int64_t clearAdvantage = kClearBits * MeanLevel(_before);
	const size_t start = number * _frameDecoder.FrameBits();
	const size_t firstSame = start + kMarkerBits + ConvolutionalCode::kMemory;
	const size_t endOfSame = start + _frameDecoder.FrameBits() - _missing;
	int64_t leastAdvantage = std::numeric_limits<int64_t>::max();
	size_t otherPlace = 0;
	for (const bool isLater : {false, true})
	{
		// The phase before the break can be the opposite of that after it
		for (const bool isInverted : {false, true})
		{
			_frameDecoder.Rotate(frame, isLater ? rotation : circle - rotation, isInverted, _rotated.Span());
			const CodedSides rotated = EncodeSides(number, _rotated.Span(), 1);
			const size_t rotatedPlace = FindBreak(rotated);
			// Between their breaks, both have the same bytes for what was received, but on the timing of different
			// sides. That one side is better there says nothing about the frame.
			const BitRange same = {.first = std::max(isLater ? rotatedPlace : place, firstSame),
				.end = std::min(isLater ? place : rotatedPlace, endOfSame)};
			const int64_t advantage =
				Contradiction(rotated, rotatedPlace, same) - Contradiction(sides, place, same);
			if (advantage >= leastAdvantage)
				continue;
			leastAdvantage = advantage;
			otherPlace = rotatedPlace;
			std::swap(_rotated, _bestRotated);
		}
	}
	if (leastAdvantage >= clearAdvantage)
		return result;
	result.isGood = false;
	if (leastAdvantage > -clearAdvantage)
		return result;
	const CcsdsFrameDecoder::Result other = DecodeWithBreak(number, otherPlace, frame);
	return std::ranges::equal(frame, _bestRotated.Span()) ? other : result;
}

// The bits that were decoded on the timing after the break, at the places in a frame where they would be sent
void BrokenFrameDecoder::ShiftDecodedAfter(size_t start)
{
	const ptrdiff_t firstBit = static_cast<ptrdiff_t>(start) - static_cast<ptrdiff_t>(_missing);
	const std::span<const uint8_t> decoded = _decodedAfter.Span();
	const auto byteAt = [decoded](ptrdiff_t index) -> uint32_t
	{
		return index >= 0 && index < std::ssize(decoded) ? decoded[static_cast<size_t>(index)] : 0;
	};
	for (size_t i = 0; i < _shifted.Size(); ++i)
	{
		const ptrdiff_t bit = firstBit + static_cast<ptrdiff_t>(8 * i);
		const ptrdiff_t byte = bit >> 3; // rounded down, also below 0
		const uint32_t two = byteAt(byte) << 8 | byteAt(byte + 1);
		_shifted[i] = static_cast<uint8_t>(two >> (8 - (bit & 7)));
	}
}

CcsdsFrameDecoder::Result BrokenFrameDecoder::DecodeWithBreak(size_t number, size_t breakPlace,
	std::span<uint8_t> frame)
{
	_breakPlace = breakPlace;
	const size_t start = number * _frameDecoder.FrameBits();
	const size_t count = _firstSoft.Size();
	// In the frame, from where to where bits are missing
	const auto inFrame = [&](size_t bit) { return std::clamp(bit, start, start + count) - start; };
	const size_t firstMissing = inFrame(breakPlace);
	const size_t firstAfter = inFrame(breakPlace + _missing);
	const auto join = [&](std::span<const int16_t> before, std::span<const int16_t> after, std::span<int16_t> soft)
	{
		const auto first = static_cast<ptrdiff_t>(std::min(start, before.size()));
		std::copy_n(before.begin() + first, firstMissing, soft.begin());
		std::ranges::fill(soft.subspan(firstMissing, firstAfter - firstMissing), int16_t{0});
		if (firstAfter < count)
			std::ranges::copy(after.subspan(start + firstAfter - _missing, count - firstAfter), &soft[firstAfter]);
	};
	join(_before.first, _after.first, _firstSoft.Span());
	join(_before.second, _after.second, _secondSoft.Span());

	const size_t bits = _frameDecoder.FrameBits();
	const size_t firstDoubtful = std::min(inFrame(breakPlace - std::min(breakPlace, kDoubtfulBits)), bits);
	const size_t lastDoubtful = std::min(inFrame(breakPlace + _missing + kDoubtfulBits), bits);
	const CcsdsFrameDecoder::ByteRange missing = {
		.first = firstDoubtful / 8,
		.count = firstDoubtful == lastDoubtful ? 0 : (lastDoubtful + 7) / 8 - firstDoubtful / 8,
	};
	return _frameDecoder.Decode({_firstSoft.Span(), _secondSoft.Span()}, missing, frame);
}

} // namespace bitstream
