// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/TripleBuffer.hpp"
#include "dsp/DownConverter.hpp"
#include "modules/IBlockProcessor.hpp"
#include "modules/RecordingSwitch.hpp"
#include "modules/recorder/BasebandSettings.hpp"

#include <complex>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace modules
{

// What the main thread sends to the processor
struct BasebandControl
{
	BasebandCapture capture = BasebandCapture::Full; // counts from the next run on, as the width does
	int sliceWidth = 0;
	double sliceCenter = 0; // Hz, RF. Doesn't move while a file is open.
	dsp::Converter converter; // that the frequency was calculated with
	BasebandFormat format = BasebandFormat::Native;
	RecordingRequest recording;
};

// Writes the blocks of one stream into a SigMF file, or a slice of them, in the format that the user picked. The half
// of the recorder that runs on its processing thread.
class BasebandProcessor final : public IBlockProcessor
{
public:
	explicit BasebandProcessor(RecordingWriter& writer) : _writer(writer), _recording(writer) {}

	// Main thread
	void SetControl(const BasebandControl& control) { _control.Write(control); }
	const RecordingProgress& LatestProgress();

	void ApplySettings() override;
	void StreamStarted(const dsp::StreamInfo& stream) override;
	void Process(const dsp::Block& block) override;
	void SamplesLost(uint64_t count) override { _skippedSamples += count; }
	void StreamEnded(dsp::RunEnd end) override;

private:
	struct Samples
	{
		dsp::SampleFormat format;
		bool isMirrored;
		std::span<const std::byte> bytes;
	};

	// From the middle of the block's span to that of the slice
	double SliceOffset(const dsp::BlockInfo& block) const;
	bool IsSliceInside(double offset) const;
	RecordingStart Describe(const dsp::BlockInfo& block, double sliceOffset) const;
	// The samples in the file's format, upright. Valid until the next call.
	std::span<const std::byte> Convert(const Samples& samples);

	RecordingWriter& _writer;
	RecordingFollower _recording;
	base::TripleBuffer<BasebandControl> _control;
	base::TripleBuffer<RecordingProgress> _progress;

	dsp::StreamInfo _input;
	dsp::StreamInfo _recorded; // the same, or the slice
	bool _isAsReceived = true;
	dsp::SampleFormat _fileFormat = dsp::SampleFormat::Ci16; // of the open file
	double _sliceCenter = 0; // Hz, RF
	dsp::Converter _converter;
	uint64_t _skippedSamples = 0; // of the input, since the last block that was written
	std::optional<dsp::DownConverter> _slicer; // none for the whole span
	base::AlignedBuffer<std::complex<float>> _slice;
	// A block, converted
	std::vector<std::complex<float>> _floats;
	std::vector<int16_t> _components; // I and Q
	std::vector<std::byte> _swapped;
};

} // namespace modules
