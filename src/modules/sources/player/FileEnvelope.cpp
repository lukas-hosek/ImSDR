// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/FileEnvelope.hpp"

#include "base/Thread.hpp"
#include "dsp/SampleConversion.hpp"
#include "dsp/SignalLevel.hpp"
#include "io/BasebandReader.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>

namespace modules
{

// Long enough for a steady level, short enough to read the whole envelope in moments
constexpr uint64_t kPieceSamples = 4096;

void FileEnvelope::Measure(const std::filesystem::path& file, dsp::SampleFormat format)
{
	if (file == _file && format == _format)
		return;
	Clear();
	_file = file;
	_format = format;
	_levels.assign(kPointCount, 0.0f);
	_thread = std::jthread([this, file, format](std::stop_token stop) { Run(stop, file, format); });
}

void FileEnvelope::Clear()
{
	// Waits for the thread, which stops after the piece that it is reading
	_thread = {};
	_isDone = false;
	_file.clear();
}

std::span<const float> FileEnvelope::Levels() const
{
	if (!_isDone.load(std::memory_order_acquire))
		return {};
	return _levels;
}

void FileEnvelope::Run(std::stop_token stop, const std::filesystem::path& file, dsp::SampleFormat format)
{
	base::SetUpCurrentThread("envelope", base::ThreadPriority::Normal);
	std::expected<io::BasebandReader, std::string> reader = io::BasebandReader::Open(file);
	if (!reader)
		return;
	io::SigMfMetadata metadata = reader->Metadata();
	metadata.format = format;
	reader->Reinterpret(std::move(metadata));
	const uint64_t sampleCount = reader->SampleCount();
	const uint64_t pieceSamples = std::clamp<uint64_t>(sampleCount / kPointCount, 1, kPieceSamples);
	std::vector<std::byte> bytes(pieceSamples * static_cast<uint64_t>(dsp::BytesPerSample(format)));
	std::vector<std::complex<float>> samples(pieceSamples);
	for (int point = 0; point < kPointCount; ++point)
	{
		if (stop.stop_requested())
			return;
		// The first piece at the very start, the last at the very end
		const uint64_t first = (sampleCount - pieceSamples) * static_cast<uint64_t>(point) / (kPointCount - 1);
		if (!reader->Read(first, bytes))
			return;
		dsp::ConvertToFloat(bytes, format, false, samples);
		const float power = std::max(dsp::MeasureLevel(samples).power, 1e-12f);
		_levels[static_cast<size_t>(point)] = 10 * std::log10(power);
	}

	const auto [quietest, loudest] = std::ranges::minmax(_levels);
	const float middle = (quietest + loudest) / 2;
	const float halfRange = std::max(kMinRangeDb, loudest - quietest + 2 * kMarginDb) / 2;
	for (float& level : _levels)
		level = (level - middle + halfRange) / (2 * halfRange);
	_isDone.store(true, std::memory_order_release);
}

} // namespace modules
