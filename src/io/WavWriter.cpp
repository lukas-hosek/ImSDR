// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/WavWriter.hpp"

#include <string_view>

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
	std::unique_ptr<WavWriter> writer(new WavWriter(path, sampleRate));
	if (const auto result = writer->Open(); !result)
		return std::unexpected(result.error());
	return writer;
}

void WavWriter::WriteHeader(std::ostream& file, uint64_t dataBytes) const
{
	const std::array<std::byte, kHeaderBytes> header = MakeHeader(_sampleRate, dataBytes);
	file.write(reinterpret_cast<const char*>(header.data()), header.size());
}

} // namespace io
