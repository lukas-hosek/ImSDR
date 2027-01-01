// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/FixedString.hpp"
#include "modules/RecordingMacro.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace modules
{

struct RecordingStatus
{
	enum class State
	{
		Off,
		Armed,
		Recording,
		Finishing,
		Failed
	};

	State state = State::Off;
	uint32_t requestId = 0; // the press of REC that this state belongs to
	double seconds = 0;
	uint64_t bytes = 0;
	uint64_t bytesWaiting = 0; // not on the disk yet: "38 MB left" while quitting
	uint64_t lostSamples = 0;
	base::FixedString<256> fileName;
	base::FixedString<128> error; // "Disk full, stopped"
};

// A module with a REC key
class IRecordable
{
public:
	virtual ~IRecordable() = default;

	virtual bool CanRecord() const { return true; } // false greys out REC
	virtual void SetRecording(bool on) = 0;
	virtual RecordingStatus GetRecordingStatus() const = 0;
	// Where the next recording goes: a pattern, in which the macros can stand
	virtual std::filesystem::path RecordingFolder() const = 0;
	virtual void SetRecordingFolder(const std::filesystem::path& folder) = 0;
	// For the folder and the name of the recordings
	virtual std::vector<RecordingMacro> RecordingMacros() const = 0;

	// True while a recording needs samples without interruptions: the engine then locks the SDR.
	// For the baseband recorder and the decoders of satellites. A pop in a radio's audio does no harm.
	virtual bool NeedsSdrLock() const { return false; }
};

// How a press of REC reaches the processor. Each one is used once, so a recording never restarts by itself.
struct RecordingRequest
{
	uint32_t id = 0; // a new one with every press
	bool on = false;
};

} // namespace modules
