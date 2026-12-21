// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <chrono>
#include <string>
#include <string_view>

namespace io
{

// What the fields of a name pattern stand for. The texts are empty where the recording has no such field.
struct RecordingNameFields
{
	std::string_view label; // "Radio 2"
	std::string_view mode; // "WFM"
	std::string_view format; // of the samples: "ci8"
	double centerFrequency = 0; // Hz, RF
	double sampleRate = 0;
	std::chrono::system_clock::time_point time; // of the first sample
};

// Fills in a pattern such as "{date} {time} {mode} {freq}", which gives "2026-12-13 08-30-15 UTC WFM 96.6 MHz". {date}
// is in UTC too, and {rate} in k or M, as in "8M". Anything else stays as written, also a field that the recording
// doesn't have. Characters that a file name can't have on some system become "_".
std::string ExpandRecordingName(std::string_view pattern, const RecordingNameFields& fields);

} // namespace io
