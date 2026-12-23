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

// What gave the format, the sample rate and the frequency of a recording. It is a guess as soon as one of them is.
enum class MetadataOrigin
{
	Metadata, // its .sigmf-meta file
	FileName,
	Guess,
	Edited, // by the user
};

// The part of a SigMF recording's metadata that ImSDR uses. The defaults are the guesses where nothing says more.
struct SigMfMetadata
{
	MetadataOrigin origin = MetadataOrigin::Guess;
	dsp::SampleFormat format = dsp::SampleFormat::Ci16;
	double sampleRate = 1e6; // Hz
	std::string description;
	std::string hardware;
	uint64_t trailingBytes = 0; // after the last sample in the data file
	std::vector<SigMfCapture> captures = std::vector<SigMfCapture>(1); // in the order of their samples
};

struct SigMfError
{
	std::string text; // short, for the user
	bool isUnsupported = false; // nothing is wrong with the metadata, but ImSDR can't play such samples
};

// What it doesn't say is a guess, for the format the given one
std::expected<SigMfMetadata, SigMfError> ParseSigMfMetadata(
	std::string_view json, dsp::SampleFormat guessedFormat = SigMfMetadata().format);

// Those below count as missing, and those above aren't played
constexpr double kLowestSampleRate = 1;
constexpr double kHighestSampleRate = 100e6;
std::string DescribeHighSampleRate(double sampleRate); // for the user

// Whether a file can mean such a value. False if it isn't a number.
bool IsPossibleSampleRate(double sampleRate);
bool IsPossibleFrequency(double frequency);

// Only with standard fields. ParseSigMfMetadata() reads it back the same, except for origin and trailingBytes.
std::string FormatSigMfMetadata(const SigMfMetadata& metadata);

} // namespace io
