// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/recorder/BasebandProcessor.hpp"

#include "dsp/SampleConversion.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace modules
{

// Of a slice's width: what DownConverter keeps intact on both sides of the centre
constexpr double kSlicePassband = 0.45;

// What 1.0 becomes in a ci16 file. The headroom is for filters that ring.
constexpr float kBasebandFullScale = 16384;
// More than this, and ci16 would round away some of the signal
constexpr float kMaxCi16Bits = 14;

std::string SliceWidthName(int width)
{
	return width >= 1'000'000 ? std::format("{}M", width / 1'000'000) : std::format("{}k", width / 1000);
}

dsp::StreamInfo SliceStream(const dsp::StreamInfo& span, int width)
{
	dsp::StreamInfo slice = span;
	slice.format = dsp::SampleFormat::Cf32;
	slice.sampleRate = width;
	// The noise outside the slice is gone, as with any decimation
	slice.effectiveBits += 0.5f * std::log2(static_cast<float>(span.sampleRate / width));
	return slice;
}

bool IsAsReceived(BasebandCapture capture, const dsp::StreamInfo& stream)
{
	return capture == BasebandCapture::Full && stream.decimation == 1;
}

dsp::SampleFormat RecordedFormat(BasebandFormat format, const dsp::StreamInfo& stream, bool isAsReceived)
{
	switch (format)
	{
	case BasebandFormat::Ci16: return dsp::SampleFormat::Ci16;
	case BasebandFormat::Cf32: return dsp::SampleFormat::Cf32;
	case BasebandFormat::Native: break;
	}
	// A file with floats is copied as it is, too
	if (isAsReceived)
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
	// Once the source has stopped, the slice can be moved again, while the last blocks of its file still wait here
	if (_recording.IsFileOpen())
		return;
	_sliceCenter = _control.Get().sliceCenter;
	_converter = _control.Get().converter;
}

void BasebandProcessor::StreamStarted(const dsp::StreamInfo& stream)
{
	const BasebandControl& control = _control.Get();
	_input = stream;
	_recorded = stream;
	_isAsReceived = IsAsReceived(control.capture, stream);
	_skippedSamples = 0;
	_slicer.reset();
	size_t maxSamples = static_cast<size_t>(stream.maxBlockSamples);
	if (control.capture == BasebandCapture::Slice)
	{
		_recorded = SliceStream(stream, control.sliceWidth);
		_slicer.emplace(
			stream.sampleRate, _recorded.sampleRate, kSlicePassband * control.sliceWidth, stream.maxBlockSamples);
		maxSamples = static_cast<size_t>(_slicer->MaxOutputSamples());
		_slice.Reset(maxSamples);
	}
	_floats.resize(std::max(_floats.size(), maxSamples));
	_components.resize(std::max(_components.size(), 2 * maxSamples));
	_swapped.resize(std::max(_swapped.size(), maxSamples * sizeof(std::complex<float>)));
}

void BasebandProcessor::Process(const dsp::Block& block)
{
	const dsp::BlockInfo& info = block.Info();
	const double sliceOffset = _slicer ? SliceOffset(info) : 0;
	// From before the SDR was tuned to it, or from a file whose centre moves
	if (_slicer && !IsSliceInside(sliceOffset))
	{
		_skippedSamples += static_cast<uint64_t>(block.SampleCount());
		return;
	}

	if (_recording.ShouldBegin())
	{
		_fileFormat = RecordedFormat(_control.Get().format, _recorded, _isAsReceived);
		_recording.Begin(Describe(info, sliceOffset));
	}
	// The SDR is locked while it records, but a retune from just before may still be on its way
	else if (_recording.IsFileOpen() && (_skippedSamples > 0 || info.samplesLost || info.jumped || info.retuned))
		_writer.BeginSegment(Describe(info, sliceOffset));
	_skippedSamples = 0;

	Samples samples{block.Format(), info.mirrored, block.Bytes()};
	if (_slicer)
	{
		_slicer->SetCenter(sliceOffset);
		const int count = _slicer->Process(block.Samples(), _slice.Data());
		samples = {_recorded.format, false, std::as_bytes(_slice.Span().first(static_cast<size_t>(count)))};
	}
	if (_recording.IsFileOpen() && !_writer.Write(Convert(samples)))
		_skippedSamples += static_cast<uint64_t>(block.SampleCount());
	_progress.Write(_recording.Progress());
}

// A file has one sample rate, so it can't go on in another run
void BasebandProcessor::StreamEnded(dsp::RunEnd)
{
	_recording.EndRun();
	_progress.Write(_recording.Progress());
}

double BasebandProcessor::SliceOffset(const dsp::BlockInfo& block) const
{
	// As the block's own converter labels it, see RadioProcessor
	return block.converter.ToRf(_converter.ToTuner(_sliceCenter)) - block.centerFrequency;
}

bool BasebandProcessor::IsSliceInside(double offset) const
{
	// The engine moves the slice until it touches the end of the span, with a rounding error
	constexpr double kTolerance = 1;
	return std::abs(offset) + _recorded.sampleRate / 2 <= _input.sampleRate / 2 + kTolerance;
}

RecordingStart BasebandProcessor::Describe(const dsp::BlockInfo& block, double sliceOffset) const
{
	const double skippedSamples = static_cast<double>(_skippedSamples) * _recorded.sampleRate / _input.sampleRate;
	return {
		.format = _fileFormat,
		.sampleRate = _recorded.sampleRate,
		.centerFrequency = block.centerFrequency + sliceOffset,
		.skippedSamples = static_cast<uint64_t>(std::llround(skippedSamples)),
		.time = block.time,
	};
}

std::span<const std::byte> BasebandProcessor::Convert(const Samples& samples)
{
	const size_t sampleCount = samples.bytes.size() / static_cast<size_t>(dsp::BytesPerSample(samples.format));
	if (samples.format == _fileFormat)
	{
		if (!samples.isMirrored)
			return samples.bytes;
		const std::span<std::byte> swapped = std::span(_swapped).first(samples.bytes.size());
		dsp::SwapIq(samples.bytes, samples.format, swapped);
		return swapped;
	}

	const std::span<std::complex<float>> floats = std::span(_floats).first(sampleCount);
	dsp::ConvertToFloat(samples.bytes, samples.format, samples.isMirrored, floats);
	if (_fileFormat == dsp::SampleFormat::Cf32)
		return std::as_bytes(floats);
	const std::span<int16_t> components = std::span(_components).first(2 * sampleCount);
	dsp::ConvertToCi16(floats, kBasebandFullScale, components);
	return std::as_bytes(components);
}

} // namespace modules
