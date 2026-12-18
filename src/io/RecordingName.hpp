// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <chrono>
#include <string>
#include <string_view>

namespace io
{

// What the fields of a name pattern stand for
struct RecordingNameFields
{
	std::string_view label; // "Radio 2"
	double centerFrequency = 0; // Hz, RF
	double sampleRate = 0;
	std::chrono::system_clock::time_point time; // of the first sample
};

// Fills in a pattern such as "{date}_{label}_{freq}", which gives "20261213_Radio 2_96600k". {date} is YYYYMMDD and
// {time} HHMM, both in the given zone, or in UTC without one; {freq} is in kHz, {rate} in k or M, as in "8M". Anything
// else stays as written. Characters that a file name can't have on some system become "_".
std::string ExpandRecordingName(std::string_view pattern, const RecordingNameFields& fields,
	const std::chrono::time_zone* zone);

} // namespace io
