// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <filesystem>
#include <string>

namespace modules
{

constexpr const char* kMetopAhrptName = "MetOp AHRPT";
// For the names of the files, see IRecordable::RecordingMacros()
constexpr const char* kDefaultMetopAhrptRecordingName = "{date} {time} MetOp AHRPT {freq}";

// Hz, from the carrier to the ends of the signal: 2.33 million symbols in a second, with a roll-off of 0.6
constexpr double kMetopAhrptReach = 7e6 / 3 * 1.6 / 2;
// Of this much, all has to be received. The decoder can do without the rest, but with less, it soon gets much worse.
constexpr double kMetopAhrptNeededReach = 1.1e6;

struct MetopAhrptSettings
{
	int version = 1;
	double snapHz = 100'000; // the grid that a drag or a click in the spectrum snaps to, one of kSnapSteps

	// Left alone by bookmarks
	std::string label; // empty: its name, and its number if it isn't the first
	std::filesystem::path recordingFolder; // empty: the default
	std::string recordingName = kDefaultMetopAhrptRecordingName; // empty: the default, too

	bool operator==(const MetopAhrptSettings&) const = default;
};

} // namespace modules
