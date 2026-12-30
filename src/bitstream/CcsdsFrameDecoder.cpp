// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "bitstream/CcsdsFrameDecoder.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstdlib>

namespace bitstream
{

constexpr int kRandomizerPolynomial = 0x1a9; // x^8 + x^7 + x^5 + x^3 + 1
// Attempts for a frame, each with more codewords that are certain
constexpr int kMostRounds = 6;
// With more missing bytes in it, nearly anything becomes a codeword
constexpr size_t kMostErasures = 24;
// How much worse than the best path a frame may fit. True ones are within 1.5% even at 3 dB, and those that come from
// noise or from a wrong place at least 4.7%. Only a frame with missing bytes can be wrong and fit much better, see
// BrokenFrameDecoder.
constexpr double kFitTolerance = 0.03;
// From -1 to 1. A true marker reaches 0.97 at 4 dB, and noise that looks like one about 0.7.
constexpr double kMarkerAgreement = 0.75;

constexpr size_t kMemoryBits = ConvolutionalCode::kMemory; // of the next marker, which end the last bits of a frame
// The states of the encoder after the marker, and after the first bits of the next one
constexpr ViterbiDecoder::Ends kFrameEnds = {
	.first = CcsdsFrameDecoder::kMarker.back() & (ConvolutionalCode::kStateCount - 1),
	.last = CcsdsFrameDecoder::kMarker.front() >> (8 - kMemoryBits),
};

CcsdsFrameDecoder::CcsdsFrameDecoder(const ConvolutionalCode& code, size_t codewords)
	: _code(code), _codewords(codewords),
	  _completeMarker((kMarkerBits - kMemoryBits) * code.PeriodSentBits() / code.PeriodBits()),
	  _viterbi(code, FrameBits()), _reedSolomon(ReedSolomon::kCcsds), _randomizer(kRandomizerPolynomial),
	  _sent(FrameBytes() + kMarkerBytes), _isKnown(FrameBytes() + kMarkerBytes),
	  _firstCoded(FrameBytes() + kMarkerBytes), _secondCoded(FrameBytes() + kMarkerBytes)
{
	assert(codewords <= kMostCodewords);
	code.Encode(kMarker, 0, _firstMarker, _secondMarker);
	std::ranges::copy(kMarker, _sent.Data());
}

CcsdsFrameDecoder::Result CcsdsFrameDecoder::Decode(const SoftBits& received, const ByteRange& missing,
	std::span<uint8_t> frame)
{
	assert(received.Count() == FrameBits() + kMarkerBits && frame.size() == FrameBytes());
	Result result;
	result.corrected.fill(kFailed);
	if (!HasMarkers(received))
		return result;

	const SoftBits data = received.Part(kMarkerBits, FrameBits() - kMarkerBits + kMemoryBits);
	const std::span<uint8_t> sent = _sent.Span().subspan(kMarkerBytes, (data.Count() + 7) / 8);
	_isKnown.Clear();
	int64_t best = 0;
	size_t rightCodewords = 0;
	for (int round = 0; round < kMostRounds && rightCodewords < _codewords; ++round)
	{
		if (round == 0)
		{
			best = _viterbi.Decode(data, kFrameEnds, {}, sent);
			const Comparison comparison = Compare(data);
			result.wrongBits = comparison.wrongBits;
			result.receivedBits = comparison.receivedBits;
		}
		else
			_viterbi.Decode(data, kFrameEnds, {_isKnown.Span().subspan(kMarkerBytes), sent}, sent);
		std::copy_n(_sent.Data(), frame.size(), frame.data());
		_randomizer.Apply(frame.subspan(kMarkerBytes));
		const size_t rightBefore = rightCodewords;
		for (size_t number = 0; number < _codewords; ++number)
		{
			if (result.corrected[number] != kFailed)
				continue;
			result.corrected[number] = CorrectCodeword(frame, number, missing);
			if (result.corrected[number] == kFailed)
				continue;
			++rightCodewords;
			for (size_t i = kMarkerBytes + number; i < frame.size(); i += _codewords)
				_isKnown[i] = 0xff;
		}
		if (rightCodewords == rightBefore)
			return result;
		SetSent(frame);
	}
	if (rightCodewords < _codewords || IsPeriodic())
		return result;
	const Comparison comparison = Compare(data);
	if (static_cast<double>(best - comparison.fit) >= kFitTolerance * static_cast<double>(comparison.strength))
		return result;
	result.isGood = true;
	result.wrongBits = comparison.wrongBits;
	return result;
}

// One that is mostly missing doesn't count, but then the other has to be complete
bool CcsdsFrameDecoder::HasMarkers(const SoftBits& received) const
{
	size_t mostBits = 0;
	for (const size_t place : {size_t{0}, FrameBits()})
	{
		size_t count = 0;
		int fit = 0;
		int strength = 0;
		const auto add = [&](std::span<const int16_t> soft, std::span<const uint8_t> coded)
		{
			for (size_t i = kMemoryBits; i < kMarkerBits; ++i) // the first ones depend on the bits before the marker
			{
				const int value = soft[place + i];
				count += value != 0 ? 1 : 0;
				strength += std::abs(value);
				fit += (coded[i / 8] >> (7 - i % 8) & 1) != 0 ? -value : value;
			}
		};
		add(received.first, _firstMarker);
		add(received.second, _secondMarker);
		if (count <= _completeMarker / 2)
			continue;
		if (fit < kMarkerAgreement * strength)
			return false;
		mostBits = std::max(mostBits, count);
	}
	return mostBits >= _completeMarker;
}

int CcsdsFrameDecoder::CorrectCodeword(std::span<uint8_t> frame, size_t number, const ByteRange& missing) const
{
	std::array<uint8_t, ReedSolomon::kCodewordBytes> codeword;
	std::array<uint8_t, kMostErasures> erased;
	size_t erasures = 0;
	for (size_t i = 0; i < codeword.size(); ++i)
	{
		const size_t place = kMarkerBytes + number + i * _codewords;
		codeword[i] = frame[place];
		if (place < missing.first || place >= missing.first + missing.count)
			continue;
		if (erasures == kMostErasures)
			return kFailed;
		erased[erasures++] = static_cast<uint8_t>(i);
	}
	const int corrected = _reedSolomon.Correct(codeword, std::span(erased).first(erasures));
	if (corrected < 0)
		return kFailed;
	for (size_t i = 0; i < codeword.size(); ++i)
		frame[kMarkerBytes + number + i * _codewords] = codeword[i];
	return corrected;
}

bool CcsdsFrameDecoder::Correct(std::span<uint8_t> frame, const ByteRange& missing)
{
	_randomizer.Apply(frame.subspan(kMarkerBytes));
	std::ranges::copy(kMarker, frame.begin());
	for (size_t number = 0; number < _codewords; ++number)
	{
		if (CorrectCodeword(frame, number, missing) == kFailed)
			return false;
	}
	return true;
}

// With the marker after it
void CcsdsFrameDecoder::SetSent(std::span<const uint8_t> frame)
{
	std::ranges::copy(frame.subspan(kMarkerBytes), &_sent[kMarkerBytes]);
	_randomizer.Apply(_sent.Span().subspan(kMarkerBytes, frame.size() - kMarkerBytes));
	std::ranges::copy(kMarker, &_sent[frame.size()]);
}

void CcsdsFrameDecoder::Encode(std::span<const uint8_t> frame, std::span<uint8_t> first, std::span<uint8_t> second)
{
	SetSent(frame);
	_code.Encode(_sent.Span(), 0, first, second);
}

void CcsdsFrameDecoder::Rotate(std::span<const uint8_t> frame, size_t bytes, bool isInverted,
	std::span<uint8_t> rotated)
{
	SetSent(frame);
	const std::span<const uint8_t> sent = _sent.Span().subspan(kMarkerBytes, frame.size() - kMarkerBytes);
	std::ranges::copy(kMarker, rotated.begin());
	const std::span<uint8_t> data = rotated.subspan(kMarkerBytes);
	std::ranges::rotate_copy(sent, sent.end() - static_cast<ptrdiff_t>(bytes), data.begin());
	for (uint8_t& byte : data)
		byte ^= isInverted ? 0xff : 0;
	_randomizer.Apply(data);
}

// Of what was received after the marker with the frame in _sent
CcsdsFrameDecoder::Comparison CcsdsFrameDecoder::Compare(const SoftBits& received)
{
	using base::Shorts16;
	_code.Encode(_sent.Span(), 0, _firstCoded.Span(), _secondCoded.Span());
	Comparison result;
	base::Ints8 fit;
	base::Ints8 strength;
	const auto compare = [&](std::span<const int16_t> soft, std::span<const uint8_t> coded)
	{
		for (size_t i = 0; i < soft.size(); i += Shorts16::kSize)
		{
			std::array<int16_t, Shorts16::kSize> last{};
			const int16_t* values = &soft[i];
			if (i + last.size() > soft.size())
			{
				std::copy(soft.begin() + static_cast<ptrdiff_t>(i), soft.end(), last.begin());
				values = last.data();
			}
			const uint16_t bits = static_cast<uint16_t>(coded[i / 8] << 8 | coded[i / 8 + 1]);
			const Shorts16 agreement = Shorts16::Load(values).WithSigns(Shorts16::SignsOfBits(bits));
			const Shorts16 clearness = Abs(agreement);
			fit += MultiplyAddPairs(agreement, Shorts16(1));
			strength += MultiplyAddPairs(clearness, Shorts16(1));
			const uint32_t flags = TopBits(agreement, IsHigher(clearness, Shorts16()));
			result.wrongBits += std::popcount(flags & 0xffff);
			result.receivedBits += std::popcount(flags >> 16);
		}
	};
	compare(received.first, _firstCoded.Span().subspan(kMarkerBytes));
	compare(received.second, _secondCoded.Span().subspan(kMarkerBytes));
	result.fit = fit.Sum();
	result.strength = strength.Sum();
	return result;
}

// Whether the bits of the frame in _sent repeat after 96. Most such patterns are codewords without any errors, for
// example if all bytes of a codeword are the same. No signal at all gives bits that repeat after 1, and a strong
// carrier, because of the puncturing, after 3. No satellite sends them.
bool CcsdsFrameDecoder::IsPeriodic() const
{
	constexpr size_t kPeriodBytes = 12;
	const std::span<const uint8_t> bytes = _sent.Span().subspan(kMarkerBytes, FrameBytes() - kMarkerBytes);
	size_t same = 0;
	for (size_t i = kPeriodBytes; i < bytes.size(); ++i)
		same += bytes[i] == bytes[i - kPeriodBytes] ? 1 : 0;
	return 2 * same > bytes.size() - kPeriodBytes;
}

} // namespace bitstream
