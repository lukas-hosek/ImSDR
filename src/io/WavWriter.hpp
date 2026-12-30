// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "io/FrameFileWriter.hpp"

#include <array>

namespace io
{

// Writes 16-bit stereo samples as WAV, and beyond 4 GB as RF64 (EBU Tech 3306). The header always has room for the
// sizes of RF64, so it never has to move.
class WavWriter final : public FrameFileWriter
{
public:
	static constexpr size_t kHeaderBytes = 80;
	static constexpr uint32_t kBytesPerFrame = 4;

	static std::array<std::byte, kHeaderBytes> MakeHeader(uint32_t sampleRate, uint64_t dataBytes);

	static std::expected<std::unique_ptr<WavWriter>, std::string> Create(const std::filesystem::path& path,
		uint32_t sampleRate);

private:
	WavWriter(std::filesystem::path path, uint32_t sampleRate)
		: FrameFileWriter(std::move(path), kHeaderBytes, kBytesPerFrame), _sampleRate(sampleRate)
	{
	}

	void WriteHeader(std::ostream& file, uint64_t dataBytes) const override;

	const uint32_t _sampleRate;
};

} // namespace io
