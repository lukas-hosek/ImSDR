// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/SigMfWriter.hpp"

#include <system_error>
#include <utility>

namespace io
{

std::expected<std::unique_ptr<SigMfWriter>, std::string> SigMfWriter::Create(const std::filesystem::path& dataPath,
	const std::filesystem::path& metadataPath, SigMfMetadata metadata)
{
	std::ofstream data(dataPath, std::ios::binary | std::ios::noreplace);
	if (!data)
		return std::unexpected(DescribeWriteFailure(dataPath.parent_path()));

	std::ofstream metadataFile(metadataPath, std::ios::binary | std::ios::noreplace);
	const bool madeMetadataFile = metadataFile.is_open();
	metadataFile << FormatSigMfMetadata(metadata);
	metadataFile.close();
	if (!metadataFile)
	{
		std::string failure = DescribeWriteFailure(dataPath.parent_path());
		data.close();
		std::error_code ignored;
		std::filesystem::remove(dataPath, ignored);
		// It may be someone else's, made a moment ago under the same name
		if (madeMetadataFile)
			std::filesystem::remove(metadataPath, ignored);
		return std::unexpected(std::move(failure));
	}
	return std::unique_ptr<SigMfWriter>(new SigMfWriter(dataPath, metadataPath, std::move(data), std::move(metadata)));
}

SigMfWriter::SigMfWriter(std::filesystem::path dataPath, std::filesystem::path metadataPath, std::ofstream data,
	SigMfMetadata metadata)
	: _dataPath(std::move(dataPath)), _metadataPath(std::move(metadataPath)), _data(std::move(data)),
	  _metadata(std::move(metadata))
{
}

std::expected<void, std::string> SigMfWriter::BeginSegment(const SigMfCapture& capture)
{
	// A segment without samples says nothing
	if (_metadata.captures.back().firstSample == capture.firstSample)
		_metadata.captures.back() = capture;
	else
		_metadata.captures.push_back(capture);
	return ReplaceMetadata();
}

std::expected<void, std::string> SigMfWriter::Write(std::span<const std::byte> samples)
{
	_data.write(reinterpret_cast<const char*>(samples.data()), static_cast<std::streamsize>(samples.size()));
	if (!_data)
		return std::unexpected(WriteFailure());
	return {};
}

std::expected<void, std::string> SigMfWriter::Flush()
{
	_data.flush();
	if (!_data)
		return std::unexpected(WriteFailure());
	return {};
}

std::expected<void, std::string> SigMfWriter::Finish()
{
	// The metadata is complete already, and a data file that ends in the middle of a sample can still be read
	_data.close();
	if (_data.fail())
		return std::unexpected(WriteFailure());
	return {};
}

std::expected<void, std::string> SigMfWriter::ReplaceMetadata()
{
	std::filesystem::path partPath = _metadataPath;
	partPath += ".part";
	std::ofstream file(partPath, std::ios::binary | std::ios::trunc);
	file << FormatSigMfMetadata(_metadata);
	file.close();
	std::error_code error;
	if (file)
		std::filesystem::rename(partPath, _metadataPath, error);
	if (!file || error)
	{
		std::string failure = WriteFailure();
		std::filesystem::remove(partPath, error);
		return std::unexpected(std::move(failure));
	}
	return {};
}

std::string SigMfWriter::WriteFailure() const
{
	return DescribeWriteFailure(_dataPath.parent_path());
}

} // namespace io
