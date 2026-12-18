// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Block.hpp"

#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace io
{

// From here on, the samples have this frequency and time. A file has at least one, at its start.
struct SigMfCapture
{
	uint64_t firstSample = 0; // in the file
	double frequency = 0; // Hz, RF
	std::optional<std::chrono::system_clock::time_point> time; // when the first sample was received
	std::optional<uint64_t> globalIndex; // of the first sample in the original signal, so a jump in it shows a gap
};

// The part of a SigMF recording's metadata that ImSDR uses
struct SigMfMetadata
{
	dsp::SampleFormat format = dsp::SampleFormat::Cf32;
	double sampleRate = 0; // Hz
	std::string description;
	std::string hardware;
	uint64_t trailingBytes = 0; // after the last sample in the data file
	std::vector<SigMfCapture> captures; // in the order of their samples
};

// The error is a short text for the user
std::expected<SigMfMetadata, std::string> ParseSigMfMetadata(std::string_view json);

// Only with standard fields. ParseSigMfMetadata() reads it back the same, except for trailingBytes.
std::string FormatSigMfMetadata(const SigMfMetadata& metadata);

} // namespace io
