// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/WavWriter.hpp"

#include "io/DiskSpace.hpp"

#include <algorithm>
#include <system_error>
#include <utility>

namespace io
{

constexpr uint64_t kLargestRiffSize = 0xFFFFFFFF;

static void PutWavText(std::span<std::byte> header, size_t offset, std::string_view text)
{
	for (size_t i = 0; i < text.size(); ++i)
		header[offset + i] = static_cast<std::byte>(text[i]);
}

// Little-endian, whatever the processor is
static void PutWavNumber(std::span<std::byte> header, size_t offset, uint64_t value, size_t byteCount)
{
	for (size_t i = 0; i < byteCount; ++i)
		header[offset + i] = static_cast<std::byte>(value >> (8 * i));
}

std::array<std::byte, WavWriter::kHeaderBytes> WavWriter::MakeHeader(uint32_t sampleRate, uint64_t dataBytes)
{
	// From the size field of RIFF to the end of the file
	const uint64_t riffBytes = kHeaderBytes - 8 + dataBytes;
	const bool isRf64 = riffBytes > kLargestRiffSize;

	std::array<std::byte, kHeaderBytes> header = {};
	PutWavText(header, 0, isRf64 ? "RF64" : "RIFF");
	PutWavNumber(header, 4, isRf64 ? kLargestRiffSize : riffBytes, 4);
	PutWavText(header, 8, "WAVE");
	// Room for the sizes of RF64: a chunk that readers skip, until it becomes the ds64 chunk
	PutWavText(header, 12, isRf64 ? "ds64" : "JUNK");
	PutWavNumber(header, 16, 28, 4);
	if (isRf64)
	{
		PutWavNumber(header, 20, riffBytes, 8);
		PutWavNumber(header, 28, dataBytes, 8);
		PutWavNumber(header, 36, dataBytes / kBytesPerFrame, 8);
		// At 44, the length of a table with the sizes of other large chunks: there are none
	}
	PutWavText(header, 48, "fmt ");
	PutWavNumber(header, 52, 16, 4);
	PutWavNumber(header, 56, 1, 2); // integer samples
	PutWavNumber(header, 58, 2, 2); // channels
	PutWavNumber(header, 60, sampleRate, 4);
	PutWavNumber(header, 64, uint64_t{sampleRate} * kBytesPerFrame, 4);
	PutWavNumber(header, 68, kBytesPerFrame, 2);
	PutWavNumber(header, 70, 16, 2); // bits per sample
	PutWavText(header, 72, "data");
	PutWavNumber(header, 76, isRf64 ? kLargestRiffSize : dataBytes, 4);
	return header;
}

std::expected<std::unique_ptr<WavWriter>, std::string> WavWriter::Create(const std::filesystem::path& path,
	uint32_t sampleRate)
{
	std::ofstream file(path, std::ios::binary | std::ios::noreplace);
	const bool madeFile = file.is_open();
	const std::array<std::byte, kHeaderBytes> header = MakeHeader(sampleRate, 0);
	file.write(reinterpret_cast<const char*>(header.data()), header.size());
	file.flush();
	if (!file)
	{
		std::string failure = DescribeWriteFailure(path.parent_path());
		file.close();
		std::error_code ignored;
		// It may be someone else's, made a moment ago under the same name
		if (madeFile)
			std::filesystem::remove(path, ignored);
		return std::unexpected(std::move(failure));
	}
	return std::unique_ptr<WavWriter>(new WavWriter(path, std::move(file), sampleRate));
}

WavWriter::WavWriter(std::filesystem::path path, std::ofstream file, uint32_t sampleRate)
	: _path(std::move(path)), _file(std::move(file)), _sampleRate(sampleRate)
{
}

std::expected<void, std::string> WavWriter::Write(std::span<const std::byte> samples)
{
	_file.write(reinterpret_cast<const char*>(samples.data()), static_cast<std::streamsize>(samples.size()));
	_dataBytes += samples.size();
	if (!_file)
		return std::unexpected(Fail());
	return {};
}

std::expected<void, std::string> WavWriter::Flush()
{
	_file.flush();
	if (_file && _dataBytes != _dataBytesInHeader)
	{
		const std::array<std::byte, kHeaderBytes> header = MakeHeader(_sampleRate, _dataBytes);
		_file.seekp(0);
		_file.write(reinterpret_cast<const char*>(header.data()), header.size());
		_file.seekp(0, std::ios::end);
		_file.flush();
		_dataBytesInHeader = _dataBytes;
	}
	if (!_file)
		return std::unexpected(Fail());
	return {};
}

std::expected<void, std::string> WavWriter::Finish()
{
	_file.close();
	const bool wasWritten = !_file.fail();

	// After a full disk the stream doesn't know how much of it arrived, so the file itself tells
	std::error_code error;
	const uint64_t fileBytes = std::filesystem::file_size(_path, error);
	const uint64_t intactBytes = std::min(_intactBytes.value_or(fileBytes), fileBytes);
	if (error || intactBytes < kHeaderBytes)
		return std::unexpected(Fail());
	const uint64_t dataBytes = (intactBytes - kHeaderBytes) / kBytesPerFrame * kBytesPerFrame;
	if (kHeaderBytes + dataBytes != fileBytes)
		std::filesystem::resize_file(_path, kHeaderBytes + dataBytes, error);

	std::fstream file(_path, std::ios::binary | std::ios::in | std::ios::out);
	const std::array<std::byte, kHeaderBytes> header = MakeHeader(_sampleRate, dataBytes);
	file.write(reinterpret_cast<const char*>(header.data()), header.size());
	file.close();
	if (!wasWritten || error || !file)
		return std::unexpected(Fail());
	return {};
}

std::string WavWriter::Fail()
{
	// Right away: closing the stream may write once more what is still in its buffer, behind what has arrived already
	std::error_code error;
	const uint64_t fileBytes = std::filesystem::file_size(_path, error);
	if (!_intactBytes && !error)
		_intactBytes = fileBytes;
	return DescribeWriteFailure(_path.parent_path());
}

} // namespace io
