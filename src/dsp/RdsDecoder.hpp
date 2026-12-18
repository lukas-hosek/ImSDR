// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace dsp
{

// What a station has sent by RDS. The characters are those of RDS's own table, which RdsToUtf8() converts.
struct RdsText
{
	uint16_t programId = 0; // the station's code; 0 while there is none
	bool hasStationName = false;
	std::array<uint8_t, 8> stationName = {}; // padded with spaces
	bool hasRadioText = false;
	uint8_t radioTextLength = 0;
	std::array<uint8_t, 64> radioText = {};

	bool operator==(const RdsText&) const = default;
};

// Assembles the bits of RDS into the station's name and its radio text. Each part of them counts only once it has
// come twice in a row the same, so that a rare error that the check bits miss never shows.
class RdsDecoder final
{
public:
	void Process(std::span<const uint8_t> bits);
	const RdsText& Text() const { return _text; }
	void Reset(); // for another station

private:
	// The four blocks of each group, each with its own offset word
	static constexpr size_t kBlocks = 4;

	void TakeBit(uint8_t bit);
	void FindBlocks(uint32_t syndrome);
	void EndBlock(size_t index, std::optional<uint16_t> information);
	void TakeGroup();
	void TakeProgramId(uint16_t programId);
	void TakeStationName(size_t segment, uint16_t characters);
	void TakeRadioText(bool flag, size_t segment, std::span<const uint8_t> characters);
	void StartRadioText(bool flag, size_t segmentLength);
	void UpdateRadioText();
	void ForgetStation();

	// Finding where the blocks begin
	uint32_t _register = 0; // the last 26 bits
	uint64_t _bitCount = 0;
	bool _isSynchronous = false;
	uint64_t _lastMatchBit = 0; // of a block found while not synchronous
	size_t _lastMatchIndex = 0;
	bool _hasLastMatch = false;
	size_t _nextIndex = 0; // of the block that ends next
	int _bitsLeft = 0; // in that block
	int _errors = 0; // recent blocks with errors, less those without

	// The current group: a block that had an error is missing
	std::array<std::optional<uint16_t>, kBlocks> _blocks;

	// What came last, which counts once it comes once more
	std::optional<uint16_t> _programIdCandidate;
	std::array<std::optional<uint16_t>, 4> _stationNameCandidates;
	uint8_t _stationNameSegments = 0; // bit i: segment i has come twice

	// The radio text that is being received, in segments of four characters, or two in version B
	std::optional<bool> _radioTextFlag; // A or B: changes with each new text
	size_t _radioTextSegmentLength = 4;
	std::array<std::optional<std::array<uint8_t, 4>>, 16> _radioTextCandidates;
	std::array<std::array<uint8_t, 4>, 16> _radioTextSegments = {};
	uint16_t _radioTextSegmentsSeen = 0; // bit i: segment i has come twice

	RdsText _text;
};

// Converts characters of RDS's table, from IEC 62106, to UTF-8. Characters that it doesn't define become spaces.
std::string RdsToUtf8(std::span<const uint8_t> characters);

} // namespace dsp
