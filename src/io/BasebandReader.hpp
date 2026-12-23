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

// Reads a recording of IQ: SigMF, or a raw file such as those of SatDump, which has only samples. What isn't in a
// .sigmf-meta file then comes from the file's name, or is a guess.
class BasebandReader final
{
public:
	// Those of the files that Open() takes, without dots: "sigmf-meta;sigmf-data;cs8"
	static std::string Extensions();
	// Takes the path of the samples or of the metadata. The error is a short text for the user.
	static std::expected<BasebandReader, std::string> Open(const std::filesystem::path& path);

	const SigMfMetadata& Metadata() const { return _metadata; }
	// Why the metadata file couldn't be used, for the user. Empty if it could, and for a raw file without one.
	const std::string& MetadataProblem() const { return _metadataProblem; }
	uint64_t SampleCount() const { return _sampleCount; }
	// For a file whose metadata is wrong: reads the same bytes as if it said this
	void Reinterpret(SigMfMetadata metadata);

	// Fills destination with raw samples from the given one on; false if they can't be read
	bool Read(uint64_t firstSample, std::span<std::byte> destination);

private:
	BasebandReader(SigMfMetadata metadata, std::string metadataProblem, std::ifstream data, uint64_t dataSize);

	SigMfMetadata _metadata;
	std::string _metadataProblem;
	std::ifstream _data;
	uint64_t _dataSize; // bytes
	uint64_t _sampleCount = 0;
};

} // namespace io
