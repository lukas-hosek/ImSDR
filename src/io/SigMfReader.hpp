// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "io/SigMfMetadata.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <span>

namespace io
{

// Reads a SigMF recording: a .sigmf-meta file and the .sigmf-data file next to it
class SigMfReader final
{
public:
	// Takes the path of either file. The error is a short text for the user.
	static std::expected<SigMfReader, std::string> Open(const std::filesystem::path& path);

	const SigMfMetadata& Metadata() const { return _metadata; }
	uint64_t SampleCount() const { return _sampleCount; }

	// Fills destination with raw samples from the given one on; false if they can't be read
	bool Read(uint64_t firstSample, std::span<std::byte> destination);

private:
	SigMfReader(SigMfMetadata metadata, std::ifstream data, uint64_t sampleCount);

	SigMfMetadata _metadata;
	std::ifstream _data;
	uint64_t _sampleCount;
};

} // namespace io
