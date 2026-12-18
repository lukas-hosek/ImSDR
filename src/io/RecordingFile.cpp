// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/RecordingFile.hpp"

#include "base/Paths.hpp"
#include "io/SigMfWriter.hpp"
#include "io/WavWriter.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <system_error>
#include <vector>

namespace io
{

// The system keeps a little room for itself, and a write fails when less is left than it needs
constexpr uintmax_t kNearlyFullBytes = uintmax_t{1} << 20;
constexpr int kMaxNameNumber = 9999;

std::string DescribeWriteFailure(const std::filesystem::path& folder)
{
	std::error_code error;
	const std::filesystem::space_info space = std::filesystem::space(folder, error);
	if (!error && space.available < kNearlyFullBytes)
		return "Disk full";
	return "Can't write the file";
}

// The first is the one with the samples. With +=, because a name may contain dots.
static std::vector<std::filesystem::path> PathsOfRecording(FileFormat format, const std::filesystem::path& stem)
{
	const auto withExtension = [&stem](const char* extension)
	{
		std::filesystem::path path = stem;
		path += extension;
		return path;
	};
	if (format == FileFormat::Wav)
		return {withExtension(".wav")};
	return {withExtension(".sigmf-data"), withExtension(".sigmf-meta")};
}

static std::expected<std::unique_ptr<IRecordingFile>, std::string> CreateRecordingFileAt(
	const std::vector<std::filesystem::path>& paths, const RecordingFileSpec& spec, const SigMfCapture& first)
{
	if (spec.format == FileFormat::Wav)
		return WavWriter::Create(paths[0], static_cast<uint32_t>(std::lround(spec.sampleRate)));
	return SigMfWriter::Create(paths[0], paths[1],
		{.format = spec.sampleFormat, .sampleRate = spec.sampleRate, .description = spec.description,
			.captures = {first}});
}

std::expected<std::unique_ptr<IRecordingFile>, std::string> CreateRecordingFile(const RecordingFileSpec& spec,
	const SigMfCapture& first)
{
	if (spec.format == FileFormat::Wav && spec.sampleFormat != dsp::SampleFormat::Ci16)
		return std::unexpected("WAV holds only 16-bit samples");

	std::error_code error;
	std::filesystem::create_directories(spec.folder, error);
	if (error || !std::filesystem::is_directory(spec.folder, error))
		return std::unexpected("Can't create the folder");

	for (int number = 1; number <= kMaxNameNumber; ++number)
	{
		const std::string name = number == 1 ? spec.name : std::format("{}_{}", spec.name, number);
		const std::vector<std::filesystem::path> paths =
			PathsOfRecording(spec.format, spec.folder / base::PathFromUtf8(name));
		const auto isTaken = [&paths]
		{
			std::error_code ignored;
			return std::ranges::any_of(paths, [&](const auto& path) { return std::filesystem::exists(path, ignored); });
		};
		if (isTaken())
			continue;
		auto file = CreateRecordingFileAt(paths, spec, first);
		// Another program may have taken the name in the meantime
		if (file || !isTaken())
			return file;
	}
	return std::unexpected("No free file name");
}

} // namespace io
