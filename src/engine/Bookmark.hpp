// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ITunable.hpp"

#include <string>

namespace engine
{

// A signal that the user wants to find again
struct Bookmark
{
	enum class Kind
	{
		Demodulator,
		Slice, // of the baseband recorder
		Baseband // only where the SDR is tuned to
	};

	Kind kind = Kind::Baseband;
	std::string demodulatorType; // its type id, for Kind::Demodulator
	std::string name;
	std::string description; // "Radio · WFM", as it was when the bookmark was made
	// Absolute RF, so that it stays right with any converter. A Baseband bookmark has only a centre: its band is the
	// span, however wide that is by then.
	modules::Band band;
	std::string state; // of the module, as JSON; empty for Kind::Baseband
};

// Why a bookmark can't be applied at the moment
enum class BookmarkObstacle
{
	None,
	UnknownType, // of a demodulator that this version doesn't have
	NoFile, // is open, and the source is the player
	FileCannotTune,
	SdrLocked,
	OutsideFile,
	OutsideLockedSpan,
	OutOfRange // of the SDR with this converter
};

} // namespace engine
