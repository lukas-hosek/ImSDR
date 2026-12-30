// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/FrameFileWriter.hpp"

#include "io/DiskSpace.hpp"

#include <algorithm>
#include <system_error>
#include <utility>

namespace io
{

FrameFileWriter::FrameFileWriter(std::filesystem::path path, uint32_t headerBytes, uint32_t bytesPerFrame)
	: _path(std::move(path)), _headerBytes(headerBytes), _bytesPerFrame(bytesPerFrame)
{
}

std::expected<void, std::string> FrameFileWriter::Open()
{
	_file.open(_path, std::ios::binary | std::ios::noreplace);
	const bool madeFile = _file.is_open();
	WriteHeader(_file, 0);
	_file.flush();
	if (!_file)
	{
		std::string failure = DescribeWriteFailure(_path.parent_path());
		_file.close();
		std::error_code ignored;
		// It may be someone else's, made a moment ago under the same name
		if (madeFile)
			std::filesystem::remove(_path, ignored);
		return std::unexpected(std::move(failure));
	}
	return {};
}

std::expected<void, std::string> FrameFileWriter::Write(std::span<const std::byte> frames)
{
	_file.write(reinterpret_cast<const char*>(frames.data()), static_cast<std::streamsize>(frames.size()));
	_dataBytes += frames.size();
	if (!_file)
		return std::unexpected(Fail());
	return {};
}

std::expected<void, std::string> FrameFileWriter::Flush()
{
	_file.flush();
	if (_file && _headerBytes > 0 && _dataBytes != _dataBytesInHeader)
	{
		_file.seekp(0);
		WriteHeader(_file, _dataBytes);
		_file.seekp(0, std::ios::end);
		_file.flush();
		_dataBytesInHeader = _dataBytes;
	}
	if (!_file)
		return std::unexpected(Fail());
	return {};
}

std::expected<void, std::string> FrameFileWriter::Finish()
{
	_file.close();
	const bool wasWritten = !_file.fail();

	// After a full disk the stream doesn't know how much of it arrived, so the file itself tells
	std::error_code error;
	const uint64_t fileBytes = std::filesystem::file_size(_path, error);
	const uint64_t intactBytes = std::min(_intactBytes.value_or(fileBytes), fileBytes);
	if (error || intactBytes < _headerBytes)
		return std::unexpected(Fail());
	const uint64_t dataBytes = (intactBytes - _headerBytes) / _bytesPerFrame * _bytesPerFrame;
	if (_headerBytes + dataBytes != fileBytes)
		std::filesystem::resize_file(_path, _headerBytes + dataBytes, error);

	std::fstream file(_path, std::ios::binary | std::ios::in | std::ios::out);
	WriteHeader(file, dataBytes);
	file.close();
	if (!wasWritten || error || !file)
		return std::unexpected(Fail());
	return {};
}

std::string FrameFileWriter::Fail()
{
	// Right away: closing the stream may write once more what is still in its buffer, behind what has arrived already
	std::error_code error;
	const uint64_t fileBytes = std::filesystem::file_size(_path, error);
	if (!_intactBytes && !error)
		_intactBytes = fileBytes;
	return DescribeWriteFailure(_path.parent_path());
}

} // namespace io
