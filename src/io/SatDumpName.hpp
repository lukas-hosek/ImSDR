// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <chrono>
#include <optional>
#include <string_view>

namespace io
{

// What SatDump writes into the name of a recording: "2026-04-18_08-42-10_6000000SPS_1701300000Hz.cs8"
struct SatDumpName
{
	double sampleRate = 0; // Hz
	double centerFrequency = 0; // Hz, RF
	std::optional<std::chrono::system_clock::time_point> time; // when the first sample was received
};

// Text before and after the rate and the frequency doesn't matter. Nothing if either is missing or impossible.
std::optional<SatDumpName> ParseSatDumpName(std::string_view fileName);

} // namespace io
