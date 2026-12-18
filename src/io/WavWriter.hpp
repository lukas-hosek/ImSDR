// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "io/RecordingFile.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <optional>

namespace io
{

// Writes 16-bit stereo samples as WAV, and beyond 4 GB as RF64 (EBU Tech 3306). The header always has room for the
// sizes of RF64, so it never has to move.
class WavWriter final : public IRecordingFile
{
public:
	static constexpr size_t kHeaderBytes = 80;
	static constexpr uint32_t kBytesPerFrame = 4;

	static std::array<std::byte, kHeaderBytes> MakeHeader(uint32_t sampleRate, uint64_t dataBytes);

	// The file may not exist yet. If it can't be made, nothing is left behind.
	static std::expected<std::unique_ptr<WavWriter>, std::string> Create(const std::filesystem::path& path,
		uint32_t sampleRate);

	const std::filesystem::path& Path() const override { return _path; }
	std::expected<void, std::string> BeginSegment(const SigMfCapture&) override { return {}; }
	std::expected<void, std::string> Write(std::span<const std::byte> samples) override;
	std::expected<void, std::string> Flush() override;
	// Also after an error: the header then gives the whole frames that made it to the disk
	std::expected<void, std::string> Finish() override;

private:
	WavWriter(std::filesystem::path path, std::ofstream file, uint32_t sampleRate);

	// What to tell the user. Also notes how far the file is intact.
	std::string Fail();

	std::filesystem::path _path;
	std::ofstream _file;
	uint32_t _sampleRate;
	uint64_t _dataBytes = 0; // handed to the stream
	uint64_t _dataBytesInHeader = 0;
	std::optional<uint64_t> _intactBytes; // of the file, after an error
};

} // namespace io
