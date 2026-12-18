// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/RdsDecoder.hpp"

#include <algorithm>

namespace dsp
{

constexpr int kRdsBlockBits = 26;
constexpr uint32_t kRdsCheckPolynomial = 0x5B9; // x^10 + x^8 + x^7 + x^5 + x^4 + x^3 + 1
// Added to the check bits, so that each block can be told from the others: A, B, C, D, and C' for the third block of
// version B
constexpr std::array<uint32_t, 4> kRdsOffsetWords = {0x0FC, 0x198, 0x168, 0x1B4};
constexpr uint32_t kRdsOffsetWordCPrime = 0x350;
// Blocks with errors, less those without, until it looks for the beginning of the blocks again
constexpr int kRdsMaxErrors = 20;
constexpr uint8_t kRdsEndOfText = 0x0D;

// What is left of a block after dividing it by the polynomial: of a block without errors, its offset word
static uint32_t RdsSyndrome(uint32_t block)
{
	for (int bit = kRdsBlockBits - 1; bit >= 10; --bit)
	{
		if ((block & (1u << bit)) != 0)
			block ^= kRdsCheckPolynomial << (bit - 10);
	}
	return block;
}

// 0 to 3 for the blocks A to D, or none
static std::optional<size_t> RdsBlockIndex(uint32_t syndrome)
{
	if (syndrome == kRdsOffsetWordCPrime)
		return 2;
	const auto found = std::ranges::find(kRdsOffsetWords, syndrome);
	if (found == kRdsOffsetWords.end())
		return std::nullopt;
	return static_cast<size_t>(found - kRdsOffsetWords.begin());
}

void RdsDecoder::Reset() { *this = RdsDecoder(); }

void RdsDecoder::Process(std::span<const uint8_t> bits)
{
	for (const uint8_t bit : bits)
		TakeBit(bit);
}

void RdsDecoder::TakeBit(uint8_t bit)
{
	_register = ((_register << 1) | bit) & ((1u << kRdsBlockBits) - 1);
	++_bitCount;
	const uint32_t syndrome = RdsSyndrome(_register);
	if (!_isSynchronous)
	{
		FindBlocks(syndrome);
		return;
	}
	if (--_bitsLeft > 0)
		return;
	_bitsLeft = kRdsBlockBits;
	const size_t index = _nextIndex;
	_nextIndex = (index + 1) % kBlocks;
	if (RdsBlockIndex(syndrome) == index)
	{
		_errors = std::max(0, _errors - 1);
		EndBlock(index, static_cast<uint16_t>(_register >> 10));
		return;
	}
	EndBlock(index, std::nullopt);
	if (++_errors > kRdsMaxErrors)
	{
		_isSynchronous = false;
		_hasLastMatch = false;
	}
}

// Two blocks in the right order and at the right distance are hardly ever a coincidence
void RdsDecoder::FindBlocks(uint32_t syndrome)
{
	const std::optional<size_t> index = RdsBlockIndex(syndrome);
	if (!index || _bitCount < kRdsBlockBits)
		return;
	const uint64_t distance = _bitCount - _lastMatchBit;
	if (_hasLastMatch && distance % kRdsBlockBits == 0 && distance <= kBlocks * kRdsBlockBits
		&& (_lastMatchIndex + distance / kRdsBlockBits) % kBlocks == *index)
	{
		_isSynchronous = true;
		_errors = 0;
		_blocks = {};
		_bitsLeft = kRdsBlockBits;
		_nextIndex = (*index + 1) % kBlocks;
		EndBlock(*index, static_cast<uint16_t>(_register >> 10));
		return;
	}
	_hasLastMatch = true;
	_lastMatchBit = _bitCount;
	_lastMatchIndex = *index;
}

void RdsDecoder::EndBlock(size_t index, std::optional<uint16_t> information)
{
	if (index == 0)
		_blocks = {};
	_blocks[index] = information;
	if (index == kBlocks - 1)
		TakeGroup();
}

void RdsDecoder::TakeGroup()
{
	const auto& [a, b, c, d] = _blocks;
	if (!b)
		return;
	const unsigned type = *b >> 12;
	const bool isVersionB = ((*b >> 11) & 1) != 0;
	// In version B, the third block repeats the station's code
	if (a)
		TakeProgramId(*a);
	else if (isVersionB && c)
		TakeProgramId(*c);

	if (type == 0 && d)
		TakeStationName(*b & 3, *d);
	if (type == 2)
	{
		const bool flag = ((*b >> 4) & 1) != 0;
		const size_t segment = *b & 15;
		if (!isVersionB && c && d)
		{
			const std::array<uint8_t, 4> characters = {static_cast<uint8_t>(*c >> 8), static_cast<uint8_t>(*c & 0xFF),
				static_cast<uint8_t>(*d >> 8), static_cast<uint8_t>(*d & 0xFF)};
			TakeRadioText(flag, segment, characters);
		}
		else if (isVersionB && d)
		{
			const std::array<uint8_t, 2> characters = {static_cast<uint8_t>(*d >> 8), static_cast<uint8_t>(*d & 0xFF)};
			TakeRadioText(flag, segment, characters);
		}
	}
	_blocks = {};
}

void RdsDecoder::TakeProgramId(uint16_t programId)
{
	const bool isConfirmed = _programIdCandidate == programId;
	_programIdCandidate = programId;
	if (!isConfirmed || programId == _text.programId)
		return;
	// Another station: nothing of the one before is right for it
	if (_text.programId != 0)
		ForgetStation();
	_text.programId = programId;
}

void RdsDecoder::ForgetStation()
{
	_stationNameCandidates = {};
	_stationNameSegments = 0;
	_radioTextFlag.reset();
	_radioTextCandidates = {};
	_radioTextSegmentsSeen = 0;
	_text = {};
}

void RdsDecoder::TakeStationName(size_t segment, uint16_t characters)
{
	const bool isConfirmed = _stationNameCandidates[segment] == characters;
	_stationNameCandidates[segment] = characters;
	if (!isConfirmed)
		return;
	_text.stationName[2 * segment] = static_cast<uint8_t>(characters >> 8);
	_text.stationName[2 * segment + 1] = static_cast<uint8_t>(characters & 0xFF);
	_stationNameSegments |= static_cast<uint8_t>(1u << segment);
	_text.hasStationName = _stationNameSegments == 0xF;
}

void RdsDecoder::StartRadioText(bool flag, size_t segmentLength)
{
	_radioTextFlag = flag;
	_radioTextSegmentLength = segmentLength;
	_radioTextCandidates = {};
	_radioTextSegmentsSeen = 0;
}

void RdsDecoder::TakeRadioText(bool flag, size_t segment, std::span<const uint8_t> characters)
{
	// The station toggles the flag for each new text. Until that is complete, the one before stays.
	if (_radioTextFlag != flag || characters.size() != _radioTextSegmentLength)
		StartRadioText(flag, characters.size());
	std::array<uint8_t, 4> padded = {};
	std::ranges::copy(characters, padded.begin());
	const bool isConfirmed = _radioTextCandidates[segment] == padded;
	_radioTextCandidates[segment] = padded;
	if (!isConfirmed)
		return;
	_radioTextSegments[segment] = padded;
	_radioTextSegmentsSeen |= static_cast<uint16_t>(1u << segment);
	UpdateRadioText();
}

// The text is complete once every segment up to its end has come
void RdsDecoder::UpdateRadioText()
{
	std::array<uint8_t, 64> text = {};
	size_t length = 0;
	for (size_t segment = 0; segment < _radioTextSegments.size(); ++segment)
	{
		if ((_radioTextSegmentsSeen & (1u << segment)) == 0)
			return;
		const std::span<const uint8_t> characters =
			std::span(_radioTextSegments[segment]).first(_radioTextSegmentLength);
		const auto end = std::ranges::find(characters, kRdsEndOfText);
		std::copy(characters.begin(), end, &text[length]);
		length += static_cast<size_t>(end - characters.begin());
		if (end != characters.end())
			break;
	}
	_text.hasRadioText = true;
	_text.radioText = text;
	_text.radioTextLength = static_cast<uint8_t>(length);
}

// From the code table of IEC 62106, for 0x80 to 0xFF. Below that, it is ASCII but for five characters.
constexpr std::array<const char*, 128> kRdsUpperCharacters = {
	"á", "à", "é", "è", "í", "ì", "ó", "ò", "ú", "ù", "Ñ", "Ç", "Ş", "ß", "¡", "Ĳ",
	"â", "ä", "ê", "ë", "î", "ï", "ô", "ö", "û", "ü", "ñ", "ç", "ş", "ğ", "ı", "ĳ",
	"ª", "α", "©", "‰", "Ğ", "ě", "ň", "ő", "π", "€", "£", "$", "←", "↑", "→", "↓",
	"º", "¹", "²", "³", "±", "İ", "ń", "ű", "µ", "¿", "÷", "°", "¼", "½", "¾", "§",
	"Á", "À", "É", "È", "Í", "Ì", "Ó", "Ò", "Ú", "Ù", "Ř", "Č", "Š", "Ž", "Ð", "Ŀ",
	"Â", "Ä", "Ê", "Ë", "Î", "Ï", "Ô", "Ö", "Û", "Ü", "ř", "č", "š", "ž", "đ", "ŀ",
	"Ã", "Å", "Æ", "Œ", "ŷ", "Ý", "Õ", "Ø", "Þ", "Ŋ", "Ŕ", "Ć", "Ś", "Ź", "Ŧ", "ð",
	"ã", "å", "æ", "œ", "ŵ", "ý", "õ", "ø", "þ", "ŋ", "ŕ", "ć", "ś", "ź", "ŧ", " "};

std::string RdsToUtf8(std::span<const uint8_t> characters)
{
	std::string text;
	for (const uint8_t character : characters)
	{
		switch (character)
		{
		case 0x24:
			text += "¤";
			break;
		case 0x5E:
			text += "―";
			break;
		case 0x60:
			text += "‖";
			break;
		case 0x7E:
			text += "¯";
			break;
		default:
			if (character >= 0x80)
				text += kRdsUpperCharacters[character - 0x80];
			else if (character >= 0x20 && character < 0x7F)
				text += static_cast<char>(character);
			else
				text += ' ';
		}
	}
	return text;
}

} // namespace dsp
