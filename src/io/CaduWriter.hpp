// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "io/FrameFileWriter.hpp"

namespace io
{

// Writes the frames of a satellite (CADUs of CCSDS 131.0-B) one after the other, each with its sync marker, and
// nothing else
class CaduWriter final : public FrameFileWriter
{
public:
	static std::expected<std::unique_ptr<CaduWriter>, std::string> Create(const std::filesystem::path& path,
		uint32_t frameBytes);

private:
	CaduWriter(std::filesystem::path path, uint32_t frameBytes) : FrameFileWriter(std::move(path), 0, frameBytes) {}

	void WriteHeader(std::ostream&, uint64_t) const override {}
};

} // namespace io
