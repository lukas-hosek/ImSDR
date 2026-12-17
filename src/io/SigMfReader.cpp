// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SigMfReader.hpp"

#include <iterator>
#include <system_error>
#include <utility>

namespace io
{

constexpr const char* kMetadataExtension = ".sigmf-meta";
constexpr const char* kDataExtension = ".sigmf-data";

std::expected<SigMfReader, std::string> SigMfReader::Open(const std::filesystem::path& path)
{
	const std::string extension = path.extension().string();
	if (extension != kMetadataExtension && extension != kDataExtension)
		return std::unexpected("This isn't a SigMF recording");

	std::ifstream metadataFile(std::filesystem::path(path).replace_extension(kMetadataExtension), std::ios::binary);
	if (!metadataFile)
		return std::unexpected("The metadata file can't be opened");
	const std::string json(std::istreambuf_iterator<char>(metadataFile), {});
	std::expected<SigMfMetadata, std::string> metadata = ParseSigMfMetadata(json);
	if (!metadata)
		return std::unexpected(metadata.error());

	const std::filesystem::path dataPath = std::filesystem::path(path).replace_extension(kDataExtension);
	std::error_code error;
	const uint64_t size = std::filesystem::file_size(dataPath, error);
	std::ifstream data(dataPath, std::ios::binary);
	if (error || !data)
		return std::unexpected("The data file can't be opened");
	// A recording that was cut off can end in the middle of a sample
	const uint64_t usedSize = size - std::min(size, metadata->trailingBytes);
	const uint64_t sampleCount = usedSize / static_cast<uint64_t>(dsp::BytesPerSample(metadata->format));
	if (sampleCount == 0)
		return std::unexpected("The recording is empty");
	std::erase_if(metadata->captures, [sampleCount](const auto& capture) { return capture.firstSample >= sampleCount; });
	return SigMfReader(std::move(*metadata), std::move(data), sampleCount);
}

SigMfReader::SigMfReader(SigMfMetadata metadata, std::ifstream data, uint64_t sampleCount)
	: _metadata(std::move(metadata)), _data(std::move(data)), _sampleCount(sampleCount)
{
}

bool SigMfReader::Read(uint64_t firstSample, std::span<std::byte> destination)
{
	const uint64_t position = firstSample * static_cast<uint64_t>(dsp::BytesPerSample(_metadata.format));
	// A failed read must not spoil the next one
	_data.clear();
	_data.seekg(static_cast<std::streamoff>(position));
	_data.read(reinterpret_cast<char*>(destination.data()), static_cast<std::streamsize>(destination.size()));
	return static_cast<bool>(_data);
}

} // namespace io
