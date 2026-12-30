// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/CaduWriter.hpp"

namespace io
{

std::expected<std::unique_ptr<CaduWriter>, std::string> CaduWriter::Create(const std::filesystem::path& path,
	uint32_t frameBytes)
{
	std::unique_ptr<CaduWriter> writer(new CaduWriter(path, frameBytes));
	if (const auto result = writer->Open(); !result)
		return std::unexpected(result.error());
	return writer;
}

} // namespace io
