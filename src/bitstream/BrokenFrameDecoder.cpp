// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "bitstream/BrokenFrameDecoder.hpp"

#include <algorithm>
#include <cassert>

namespace bitstream
{

constexpr size_t kMarkerBits = CcsdsFrameDecoder::kMarkerBits;
constexpr size_t kMarkerBytes = CcsdsFrameDecoder::kMarker.size();
constexpr size_t kTailBits = ConvolutionalCode::kMemory; // of the marker after the last frame, which is known
// Reed-Solomon corrects 64 wrong bytes in a row, so one break of so many bytes will do
constexpr size_t kTriedBytes = 32;
// A few missing bytes are corrected like wrong ones, which costs no more than telling where they are
constexpr size_t kMostUnmarkedBits = 16;
constexpr size_t kDoubtfulBits = 4; // on both sides of the break, as its place isn't found exactly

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
	const CodedSide codedBefore = encode(decodedBefore, 0);
	const CodedSide codedAfter = encode(decodedAfter, 1);
	_likelyBreak = FindBreak(codedBefore, codedAfter);
}

// How well what was received of one bit fits to the coded ones
int BrokenFrameDecoder::Fit(const SoftBits& received, const CodedSide& side, size_t bit)
{
	const size_t coded = static_cast<size_t>(static_cast<ptrdiff_t>(bit) + side.offset);
	if (coded < side.begin || coded >= side.end)
		return 0;
	const auto withSign = [coded](int soft, std::span<const uint8_t> bits)
	{
		return (bits[coded / 8] >> (7 - coded % 8) & 1) != 0 ? -soft : soft;
	};
	return withSign(received.first[bit], side.first) + withSign(received.second[bit], side.second);
}

// Up to the break, the one side fits better, and from there on the other
size_t BrokenFrameDecoder::FindBreak(const CodedSide& before, const CodedSide& after) const
{
	int64_t advantage = 0;
	int64_t highest = 0;
	size_t place = 1;
	for (size_t bit = 0; bit < _received; ++bit)
	{
		advantage += Fit(_before, before, bit) - Fit(_after, after, bit);
		if (bit > 0 && advantage <= highest)
			continue;
		highest = advantage;
		place = bit + 1;
	}
	return place;
}

CcsdsFrameDecoder::Result BrokenFrameDecoder::Decode(size_t number, std::span<uint8_t> frame)
{
	const CcsdsFrameDecoder::Result result = DecodeWithBreak(number, _likelyBreak, frame);
	if (result.isGood)
		return result;
	// Some losses look like nothing but a few other bits, such as one of exactly two symbols. So the break is tried at
	// many places. Where Reed-Solomon can correct the frame, it tells the exact place itself.
	const size_t frameBits = _frameDecoder.FrameBits();
	const size_t start = number * frameBits;
	const size_t missingBytes = _missing > kMostUnmarkedBits ? (_missing + 7) / 8 : 0;
	ShiftDecodedAfter(start);
	for (size_t byte = 0; byte <= frame.size() && start + 8 * byte <= _received; byte += kTriedBytes)
	{
		const std::span<const uint8_t> head = _decodedBefore.Span().subspan(start / 8, byte);
		std::ranges::copy(head, frame.begin());
		std::ranges::copy(_shifted.Span().subspan(byte), frame.begin() + std::ssize(head));
		if (!_frameDecoder.Correct(frame, {.first = byte, .count = missingBytes}))
			continue;
		const std::span<uint8_t> first = _firstCoded.front().Span().first(frame.size() + kMarkerBytes);
		const std::span<uint8_t> second = _secondCoded.front().Span().first(frame.size() + kMarkerBytes);
		_frameDecoder.Encode(frame, first, second);
		const CodedSide side = {.first = first, .second = second, .offset = -static_cast<ptrdiff_t>(start),
			.begin = kMarkerBits, .end = frameBits};
		CodedSide sideAfter = side;
		sideAfter.offset += static_cast<ptrdiff_t>(_missing);
		const CcsdsFrameDecoder::Result corrected = DecodeWithBreak(number, FindBreak(side, sideAfter), frame);
		if (corrected.isGood)
			return corrected;
	}
	return result;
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
