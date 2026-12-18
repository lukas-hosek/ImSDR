// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SigMfReader.hpp"

#include <array>
#include <system_error>
#include <utility>

namespace io
{

constexpr const char* kMetadataExtension = ".sigmf-meta";
constexpr const char* kDataExtension = ".sigmf-data";
// Room for 100,000 annotations
constexpr size_t kMaxMetadataBytes = size_t{32} << 20;

static std::expected<std::string, std::string> ReadMetadataText(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return std::unexpected("The metadata file can't be opened");
	// With read(), because the iterators of a stream throw if the disk fails
	std::string text;
	std::array<char, 16384> part;
	while (file.read(part.data(), part.size()) || file.gcount() > 0)
	{
		text.append(part.data(), static_cast<size_t>(file.gcount()));
		if (text.size() > kMaxMetadataBytes)
			return std::unexpected("The metadata file is too large");
	}
	if (file.bad())
		return std::unexpected("The metadata file can't be read");
	return text;
}

std::expected<SigMfReader, std::string> SigMfReader::Open(const std::filesystem::path& path)
{
	const std::string extension = path.extension().string();
	if (extension != kMetadataExtension && extension != kDataExtension)
		return std::unexpected("This isn't a SigMF recording");

	std::expected<SigMfMetadata, std::string> metadata =
		ReadMetadataText(std::filesystem::path(path).replace_extension(kMetadataExtension))
			.and_then([](const std::string& json) { return ParseSigMfMetadata(json); });
	if (!metadata)
		return std::unexpected(metadata.error());

	const std::filesystem::path dataPath = std::filesystem::path(path).replace_extension(kDataExtension);
	std::error_code error;
	const uint64_t size = std::filesystem::file_size(dataPath, error);
	std::ifstream data(dataPath, std::ios::binary);
	if (error || !data)
		return std::unexpected("The data file can't be opened");
	SigMfReader reader(std::move(*metadata), std::move(data), size);
	if (reader.SampleCount() == 0)
		return std::unexpected("The recording is empty");
	return reader;
}

SigMfReader::SigMfReader(SigMfMetadata metadata, std::ifstream data, uint64_t dataSize)
	: _data(std::move(data)), _dataSize(dataSize)
{
	Reinterpret(std::move(metadata));
}

void SigMfReader::Reinterpret(SigMfMetadata metadata)
{
	_metadata = std::move(metadata);
	// A recording that was cut off can end in the middle of a sample
	const uint64_t usedSize = _dataSize - std::min(_dataSize, _metadata.trailingBytes);
	_sampleCount = usedSize / static_cast<uint64_t>(dsp::BytesPerSample(_metadata.format));
	// The first one stays, as it gives the frequency of the whole file
	const uint64_t sampleCount = std::max<uint64_t>(_sampleCount, 1);
	std::erase_if(_metadata.captures,
		[sampleCount](const SigMfCapture& capture) { return capture.firstSample >= sampleCount; });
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
