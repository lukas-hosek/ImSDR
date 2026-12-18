// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Block.hpp"
#include "io/SigMfMetadata.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace io
{

enum class FileFormat
{
	SigMf,
	Wav // 16-bit stereo, as RF64 beyond 4 GB
};

// What a new recording needs to know before its first sample
struct RecordingFileSpec
{
	FileFormat format = FileFormat::SigMf;
	std::filesystem::path folder; // made if it doesn't exist
	std::string name; // without the extension, and without the number that keeps it unique
	dsp::SampleFormat sampleFormat = dsp::SampleFormat::Ci16;
	double sampleRate = 0;
	std::string description; // SigMF only
};

// One recording being written. Every error is a short text for the user, such as "Disk full". After an error, only
// Finish() is still worth calling: it leaves a file that can be read up to the last sample on the disk.
class IRecordingFile
{
public:
	virtual ~IRecordingFile() = default;

	virtual const std::filesystem::path& Path() const = 0; // of the file with the samples
	// From here on, the samples have this frequency and time. A WAV file has no place for it.
	virtual std::expected<void, std::string> BeginSegment(const SigMfCapture& capture) = 0;
	virtual std::expected<void, std::string> Write(std::span<const std::byte> samples) = 0;
	// Hands the samples to the system and brings the header up to date, so that a crash keeps what was written
	virtual std::expected<void, std::string> Flush() = 0;
	virtual std::expected<void, std::string> Finish() = 0;
};

// Never replaces a file: if the name is taken, the new one gets a number at its end, as in "Name_2.wav".
// first.firstSample must be 0.
std::expected<std::unique_ptr<IRecordingFile>, std::string> CreateRecordingFile(const RecordingFileSpec& spec,
	const SigMfCapture& first);

// CreateRecordingFile(), or a fake disk in a test
using RecordingFileOpener = std::expected<std::unique_ptr<IRecordingFile>, std::string> (*)(
	const RecordingFileSpec& spec, const SigMfCapture& first);

// For the writers: why writing to a file in this folder failed
std::string DescribeWriteFailure(const std::filesystem::path& folder);

} // namespace io
