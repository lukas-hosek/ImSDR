// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "io/RecordingFile.hpp"

#include <cstdint>
#include <fstream>
#include <optional>
#include <ostream>

namespace io
{

// A file of frames that all have the same length, behind a header if the format has one. The header always has the
// same length, and gives how much data follows it.
class FrameFileWriter : public IRecordingFile
{
public:
	const std::filesystem::path& Path() const final { return _path; }
	std::expected<void, std::string> BeginSegment(const SigMfCapture&) final { return {}; }
	std::expected<void, std::string> Write(std::span<const std::byte> frames) final;
	std::expected<void, std::string> Flush() final;
	// Also after an error: the file then has the whole frames that made it to the disk
	std::expected<void, std::string> Finish() final;

protected:
	FrameFileWriter(std::filesystem::path path, uint32_t headerBytes, uint32_t bytesPerFrame);

	// The file may not exist yet. If it can't be made, nothing is left behind.
	std::expected<void, std::string> Open();

private:
	virtual void WriteHeader(std::ostream& file, uint64_t dataBytes) const = 0;

	// What to tell the user. Also notes how far the file is intact.
	std::string Fail();

	const std::filesystem::path _path;
	const uint32_t _headerBytes;
	const uint32_t _bytesPerFrame;
	std::ofstream _file;
	uint64_t _dataBytes = 0; // handed to the stream
	uint64_t _dataBytesInHeader = 0;
	std::optional<uint64_t> _intactBytes; // of the file, after an error
};

} // namespace io
