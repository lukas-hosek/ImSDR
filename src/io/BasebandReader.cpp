// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/BasebandReader.hpp"

#include "base/FixedString.hpp"
#include "base/Paths.hpp"
#include "io/SatDumpName.hpp"
#include "io/TextFile.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <system_error>
#include <utility>

namespace io
{

struct BasebandFileType
{
	std::string_view extension;
	std::optional<dsp::SampleFormat> format; // only of a raw file
};

constexpr std::string_view kMetadataExtension = ".sigmf-meta";
constexpr std::string_view kDataExtension = ".sigmf-data";
constexpr std::array<BasebandFileType, 10> kBasebandFileTypes = {{
	{kMetadataExtension, std::nullopt},
	{kDataExtension, std::nullopt},
	{".cs8", dsp::SampleFormat::Ci8},
	{".cu8", dsp::SampleFormat::Cu8},
	{".cs16", dsp::SampleFormat::Ci16},
	{".cf32", dsp::SampleFormat::Cf32},
	// As SatDump named them before version 1.2
	{".s8", dsp::SampleFormat::Ci8},
	{".u8", dsp::SampleFormat::Cu8},
	{".s16", dsp::SampleFormat::Ci16},
	{".f32", dsp::SampleFormat::Cf32},
}};

static std::expected<SigMfMetadata, SigMfError> ReadMetadataFile(
	const std::filesystem::path& path, dsp::SampleFormat guessedFormat)
{
	return ReadTextFile(path, "The metadata file")
		.transform_error([](std::string text) { return SigMfError{.text = std::move(text)}; })
		.and_then([guessedFormat](const std::string& json) { return ParseSigMfMetadata(json, guessedFormat); });
}

std::string BasebandReader::Extensions()
{
	std::string extensions;
	for (const BasebandFileType& type : kBasebandFileTypes)
	{
		extensions += extensions.empty() ? "" : ";";
		extensions += type.extension.substr(1);
	}
	return extensions;
}

std::expected<BasebandReader, std::string> BasebandReader::Open(const std::filesystem::path& path)
{
	const std::string extension = base::ToUtf8(path.extension());
	const auto type = std::ranges::find(kBasebandFileTypes, extension, &BasebandFileType::extension);
	if (type == kBasebandFileTypes.end())
	{
		const std::string obstacle = extension.empty() ? "The name of the file has no extension. ImSDR" :
			std::format("ImSDR doesn't play {} files. It", extension);
		return std::unexpected(obstacle + " plays SigMF, and raw IQ as .cs8, .cu8, .cs16 or .cf32.");
	}

	const bool isMetadataPath = extension == kMetadataExtension;
	const std::filesystem::path dataPath =
		isMetadataPath ? std::filesystem::path(path).replace_extension(kDataExtension) : path;
	std::error_code error;
	const uint64_t size = std::filesystem::file_size(dataPath, error);
	std::ifstream data(dataPath, std::ios::binary);
	if (error || !data)
	{
		if (!isMetadataPath)
			return std::unexpected("The file can't be opened.");
		// A longer name is cut off, so that the whole text fits into a source's status
		const std::string name = base::ToUtf8(dataPath.filename());
		const base::FixedString<80> start(name);
		return std::unexpected(std::format("The file with its samples, {}{}, can't be opened.", start.View(),
			start.View().size() < name.size() ? "…" : ""));
	}

	SigMfMetadata metadata;
	metadata.format = type->format.value_or(metadata.format);
	std::string metadataProblem;
	const std::filesystem::path metadataPath = std::filesystem::path(path).replace_extension(kMetadataExtension);
	if (!type->format || std::filesystem::exists(metadataPath, error))
	{
		std::expected<SigMfMetadata, SigMfError> read = ReadMetadataFile(metadataPath, metadata.format);
		if (read)
			metadata = std::move(*read);
		else if (read.error().isUnsupported)
			return std::unexpected(read.error().text);
		else
			metadataProblem = read.error().text;
	}

	if (metadata.origin == MetadataOrigin::Guess && type->format)
	{
		if (const std::optional<SatDumpName> name = ParseSatDumpName(base::ToUtf8(path.filename())))
		{
			if (name->sampleRate > kHighestSampleRate)
				return std::unexpected(DescribeHighSampleRate(name->sampleRate));
			metadata.origin = MetadataOrigin::FileName;
			metadata.format = *type->format;
			metadata.sampleRate = name->sampleRate;
			for (SigMfCapture& capture : metadata.captures)
				capture.frequency = name->centerFrequency;
			if (!metadata.captures[0].time)
				metadata.captures[0].time = name->time;
		}
	}

	BasebandReader reader(std::move(metadata), std::move(metadataProblem), std::move(data), size);
	if (reader.SampleCount() == 0)
		return std::unexpected("It has no samples.");
	return reader;
}

BasebandReader::BasebandReader(
	SigMfMetadata metadata, std::string metadataProblem, std::ifstream data, uint64_t dataSize)
	: _metadataProblem(std::move(metadataProblem)), _data(std::move(data)), _dataSize(dataSize)
{
	Reinterpret(std::move(metadata));
}

void BasebandReader::Reinterpret(SigMfMetadata metadata)
{
	_metadata = std::move(metadata);
	// A recording that was cut off can end in the middle of a sample
	const uint64_t usedSize = _dataSize - std::min(_dataSize, _metadata.trailingBytes);
	_sampleCount = usedSize / static_cast<uint64_t>(dsp::BytesPerSample(_metadata.format));
}

bool BasebandReader::Read(uint64_t firstSample, std::span<std::byte> destination)
{
	const uint64_t position = firstSample * static_cast<uint64_t>(dsp::BytesPerSample(_metadata.format));
	// A failed read must not spoil the next one
	_data.clear();
	_data.seekg(static_cast<std::streamoff>(position));
	_data.read(reinterpret_cast<char*>(destination.data()), static_cast<std::streamsize>(destination.size()));
	return static_cast<bool>(_data);
}

} // namespace io
