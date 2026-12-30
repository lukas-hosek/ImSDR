// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/TripleBuffer.hpp"
#include "modules/IBlockProcessor.hpp"
#include "modules/RecordingSwitch.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptChain.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptDecodeThreads.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptMeter.hpp"

#include <chrono>
#include <cstdint>
#include <optional>

namespace modules
{

// What the main thread sends to the processor
struct MetopAhrptControl
{
	double frequency = 1'701'300'000; // Hz, RF
	dsp::Converter converter; // that gave this frequency
	RecordingRequest recording;
};

// What the processor finds in the signal
struct MetopAhrptStatus
{
	bool isRunning = false; // blocks are coming in
	bool isSpanNarrow = false; // less of the signal than kMetopAhrptNeededReach is inside
	MetopAhrptReadings readings;
	RecordingProgress recording;
	uint64_t receivedFrames = 0; // in the file of that recording
	uint64_t lostFrames = 0; // between those
	dsp::QueueHealth decoding; // of the windows that wait for the decode threads
};

// The half of the decoder that runs on its processing thread
class MetopAhrptProcessor final : public IBlockProcessor, private IMetopAhrptOutput
{
public:
	explicit MetopAhrptProcessor(RecordingWriter& writer) : _writer(writer), _recording(writer) {}

	// Main thread
	void SetControl(const MetopAhrptControl& control) { _control.Write(control); }
	const MetopAhrptStatus& LatestStatus();

	void ApplySettings() override;
	void StreamStarted(const dsp::StreamInfo& stream) override;
	void Process(const dsp::Block& block) override;
	void SamplesLost(uint64_t count) override { _chain->SamplesLost(count); }
	void StreamEnded(dsp::RunEnd end) override;

private:
	void TakeWindow(const MetopAhrptDecoder::Result& window, double time) override { _meter.AddWindow(window, time); }
	void TakeFrame(const MetopAhrptFrame& frame, uint64_t lostBefore,
		std::chrono::system_clock::time_point time) override;
	void PublishStatus();

	base::TripleBuffer<MetopAhrptControl> _control;
	base::TripleBuffer<MetopAhrptStatus> _publishedStatus;
	MetopAhrptStatus _status;

	double _frequency = 0; // that it receives
	dsp::Converter _converter;
	double _spanWidth = 0; // Hz
	bool _isRestarting = false; // the last run was followed by another one with other settings of the source
	MetopAhrptMeter _meter;

	RecordingWriter& _writer;
	RecordingFollower _recording;
	std::optional<MetopAhrptDecodeThreads> _decodeThreads; // from the first run on
	std::optional<MetopAhrptChain> _chain; // while a run is going. Last, as it uses the others.
};

} // namespace modules
