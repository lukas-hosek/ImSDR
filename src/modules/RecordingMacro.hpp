// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace modules
{

struct RecordingStart;

// What can stand in the folder and the name of a module's recordings, as "{freq}"
struct RecordingMacro
{
	std::string name; // "freq"
	std::string help; // for the tooltip: "centre frequency: 96.6 MHz"
	// Called on the disk thread, when a file begins. So it uses nothing but the start and what it holds a copy of. The
	// start always has a time.
	std::function<std::string(const RecordingStart&)> value;
};

// Those that every module has: the date and the time of the first sample in UTC, and the frequency
std::vector<RecordingMacro> CommonRecordingMacros();
// The sample rate with "k" or "M", as in "8M"
RecordingMacro MakeRateMacro(std::string help);
// One whose value is known from the beginning
RecordingMacro MakeTextMacro(std::string name, std::string help, std::string value);

} // namespace modules
