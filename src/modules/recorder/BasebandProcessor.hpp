// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/TripleBuffer.hpp"
#include "modules/IBlockProcessor.hpp"
#include "modules/RecordingSwitch.hpp"
#include "modules/recorder/BasebandSettings.hpp"

#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace modules
{

// What the main thread sends to the processor
struct BasebandControl
{
	BasebandFormat format = BasebandFormat::Native;
	RecordingRequest recording;
};

// Writes the blocks of one stream into a SigMF file, in the format that the user picked. The half of the recorder that
// runs on its processing thread.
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
	RecordingStart Describe(const dsp::Block& block) const;
	// The samples in the file's format, upright. Valid until the next call.
	std::span<const std::byte> Convert(const dsp::Block& block);

	RecordingWriter& _writer;
	RecordingFollower _recording;
	base::TripleBuffer<BasebandControl> _control;
	base::TripleBuffer<RecordingProgress> _progress;

	dsp::StreamInfo _stream;
	dsp::SampleFormat _fileFormat = dsp::SampleFormat::Ci16; // of the open file
	uint64_t _skippedSamples = 0; // since the last block that was written
	// A block, converted
	std::vector<std::complex<float>> _floats;
	std::vector<int16_t> _components; // I and Q
	std::vector<std::byte> _swapped;
};

} // namespace modules
