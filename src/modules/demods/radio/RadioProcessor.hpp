// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/MixerInput.hpp"
#include "base/TripleBuffer.hpp"
#include "modules/IBlockProcessor.hpp"
#include "modules/IRecordable.hpp"
#include "modules/LevelRelay.hpp"
#include "modules/RecordingWriter.hpp"
#include "modules/demods/radio/RadioChain.hpp"

#include <atomic>
#include <optional>
#include <vector>

namespace modules
{

// What the main thread sends to the processor
struct RadioControl
{
	RadioSettings settings;
	double frequency = 100'000'000; // Hz, RF
	dsp::Converter converter; // that gave this frequency
	RecordingRequest recording;
};

// What the processor finds in the signal
struct RadioStatus
{
	bool isStereo = false;
	dsp::RdsText rds;
	// Kept while no run is going
	uint32_t recordingRequestId = 0; // the press of REC whose file began last
	bool isRecordingOver = false; // that recording ended by itself, as the run stopped
};

// The half of the radio that runs on its processing thread
class RadioProcessor final : public IBlockProcessor
{
public:
	RadioProcessor(base::Ref<audio::MixerInput> output, RecordingWriter& recording)
		: _output(std::move(output)), _recording(recording)
	{
	}

	// Main thread
	void SetControl(const RadioControl& control) { _control.Write(control); }
	// Of the audio before the volume. The peak is that since the last call. Zero while no run is going.
	dsp::SignalLevel TakeAudioLevel() { return _audioLevel.Take(); }
	double SpanWidth() const { return _spanWidth.load(std::memory_order_relaxed); } // Hz, 0 while no run is going
	// As of the last block. Empty while no run is going.
	const RadioStatus& LatestStatus();

	void ApplySettings() override;
	void StreamStarted(const dsp::StreamInfo& stream) override;
	void Process(const dsp::Block& block) override;
	void SamplesLost(uint64_t) override {} // a short pop
	void StreamEnded(dsp::RunEnd end) override;

private:
	void FollowRecordingRequest(const RecordingRequest& request);
	void BeginRecordingFile(const dsp::Block& block);
	void Record(bool onlyWhenOpen);
	void EndRecordingFile();
	void PublishStatus(bool hasSignal);

	base::TripleBuffer<RadioControl> _control;
	const base::Ref<audio::MixerInput> _output;
	LevelRelay _audioLevel;
	std::atomic<double> _spanWidth = 0;
	base::TripleBuffer<RadioStatus> _status;
	std::optional<RadioChain> _chain;
	double _stationFrequency = 0; // that the chain knows about

	RecordingWriter& _recording;
	uint32_t _recordingRequestId = 0; // the last press of REC
	bool _isRecordingWanted = false; // REC is on: a file begins with the next block
	bool _isRecordingFileOpen = false;
	uint32_t _fileRequestId = 0; // whose file began last
	bool _isRecordingOver = false;
	std::vector<int16_t> _recordingSamples; // I and Q, in the format of the file
};

} // namespace modules
