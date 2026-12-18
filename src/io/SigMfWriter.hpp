// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "io/RecordingFile.hpp"
#include "io/SigMfMetadata.hpp"

#include <fstream>

namespace io
{

// Writes a .sigmf-data file and the .sigmf-meta file beside it. The metadata is complete from the start and is
// rewritten for each segment, so the recording can be read whenever the program stops.
class SigMfWriter final : public IRecordingFile
{
public:
	// Neither file may exist yet. If one can't be made, neither is left behind.
	static std::expected<std::unique_ptr<SigMfWriter>, std::string> Create(const std::filesystem::path& dataPath,
		const std::filesystem::path& metadataPath, SigMfMetadata metadata);

	const std::filesystem::path& Path() const override { return _dataPath; }
	std::expected<void, std::string> BeginSegment(const SigMfCapture& capture) override;
	std::expected<void, std::string> Write(std::span<const std::byte> samples) override;
	std::expected<void, std::string> Flush() override;
	std::expected<void, std::string> Finish() override;

private:
	SigMfWriter(std::filesystem::path dataPath, std::filesystem::path metadataPath, std::ofstream data,
		SigMfMetadata metadata);

	// Through a second file that then takes its place, so that the metadata is never half written
	std::expected<void, std::string> ReplaceMetadata();
	std::string WriteFailure() const;

	std::filesystem::path _dataPath;
	std::filesystem::path _metadataPath;
	std::ofstream _data;
	SigMfMetadata _metadata;
};

} // namespace io
