// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/recorder/BasebandProcessor.hpp"

#include "dsp/SampleConversion.hpp"

#include <algorithm>

namespace modules
{

// What 1.0 becomes in a ci16 file. The headroom is for filters that ring.
constexpr float kBasebandFullScale = 16384;
// More than this, and ci16 would round away some of the signal
constexpr float kMaxCi16Bits = 14;

dsp::SampleFormat RecordedFormat(BasebandFormat format, const dsp::StreamInfo& stream)
{
	switch (format)
	{
	case BasebandFormat::Ci16: return dsp::SampleFormat::Ci16;
	case BasebandFormat::Cf32: return dsp::SampleFormat::Cf32;
	case BasebandFormat::Native: break;
	}
	// A file with floats is copied as it is, too
	if (stream.decimation == 1)
		return stream.format;
	return stream.effectiveBits > kMaxCi16Bits ? dsp::SampleFormat::Cf32 : dsp::SampleFormat::Ci16;
}

const RecordingProgress& BasebandProcessor::LatestProgress()
{
	_progress.Fetch();
	return _progress.Get();
}

void BasebandProcessor::ApplySettings()
{
	if (_control.Fetch())
		_recording.Follow(_control.Get().recording);
}

void BasebandProcessor::StreamStarted(const dsp::StreamInfo& stream)
{
	_stream = stream;
	_skippedSamples = 0;
	const size_t maxSamples = static_cast<size_t>(stream.maxBlockSamples);
	_floats.resize(std::max(_floats.size(), maxSamples));
	_components.resize(std::max(_components.size(), 2 * maxSamples));
	_swapped.resize(std::max(_swapped.size(), maxSamples * sizeof(std::complex<float>)));
}

void BasebandProcessor::Process(const dsp::Block& block)
{
	const dsp::BlockInfo& info = block.Info();
	if (_recording.ShouldBegin())
	{
		_fileFormat = RecordedFormat(_control.Get().format, _stream);
		_recording.Begin(Describe(block));
	}
	// The SDR is locked while it records, so a retuned block only comes from before that
	else if (_recording.IsFileOpen() && (_skippedSamples > 0 || info.samplesLost || info.jumped || info.retuned))
		_writer.BeginSegment(Describe(block));
	_skippedSamples = 0;

	if (_recording.IsFileOpen() && !_writer.Write(Convert(block)))
		_skippedSamples += static_cast<uint64_t>(block.SampleCount());
	_progress.Write(_recording.Progress());
}

// A file has one sample rate, so it can't go on in another run
void BasebandProcessor::StreamEnded(dsp::RunEnd)
{
	_recording.EndRun();
	_progress.Write(_recording.Progress());
}

RecordingStart BasebandProcessor::Describe(const dsp::Block& block) const
{
	return {
		.format = _fileFormat,
		.sampleRate = _stream.sampleRate,
		.centerFrequency = block.Info().centerFrequency,
		.skippedSamples = _skippedSamples,
		.time = block.Info().time,
	};
}

std::span<const std::byte> BasebandProcessor::Convert(const dsp::Block& block)
{
	const bool isMirrored = block.Info().mirrored;
	const size_t sampleCount = static_cast<size_t>(block.SampleCount());
	if (block.Format() == _fileFormat)
	{
		if (!isMirrored)
			return block.Bytes();
		const std::span<std::byte> swapped = std::span(_swapped).first(block.Bytes().size());
		dsp::SwapIq(block.Bytes(), block.Format(), swapped);
		return swapped;
	}

	std::span<const std::complex<float>> samples;
	if (block.Format() == dsp::SampleFormat::Cf32 && !isMirrored)
		samples = block.Samples();
	else
	{
		const std::span<std::complex<float>> floats = std::span(_floats).first(sampleCount);
		dsp::ConvertToFloat(block.Bytes(), block.Format(), isMirrored, floats);
		samples = floats;
	}
	if (_fileFormat == dsp::SampleFormat::Cf32)
		return std::as_bytes(samples);
	const std::span<int16_t> components = std::span(_components).first(2 * sampleCount);
	dsp::ConvertToCi16(samples, kBasebandFullScale, components);
	return std::as_bytes(components);
}

} // namespace modules
