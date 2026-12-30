// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptProcessor.hpp"

#include "modules/demods/metop_ahrpt/MetopAhrptSettings.hpp"

#include <cmath>

namespace modules
{

const MetopAhrptStatus& MetopAhrptProcessor::LatestStatus()
{
	_publishedStatus.Fetch();
	return _publishedStatus.Get();
}

void MetopAhrptProcessor::ApplySettings()
{
	if (_control.Fetch())
		_recording.Follow(_control.Get().recording);
	// Once the source has stopped, the decoder can be tuned again, while the last blocks of its file still wait here
	if (_recording.IsFileOpen())
		return;
	_frequency = _control.Get().frequency;
	_converter = _control.Get().converter;
}

void MetopAhrptProcessor::StreamStarted(const dsp::StreamInfo& stream)
{
	// Here, as only this class knows that it is one
	IMetopAhrptOutput& output = *this;
	if (!_decodeThreads)
		_decodeThreads.emplace();
	_chain.emplace(stream, *_decodeThreads, output);
	_spanWidth = stream.sampleRate;
	_meter.BeginRun(_isRestarting);
	_status.isRunning = true;
	PublishStatus();
}

void MetopAhrptProcessor::Process(const dsp::Block& block)
{
	const dsp::BlockInfo& info = block.Info();
	if (info.jumped)
		_chain->Jump();
	// As the block's own converter labels it, see RadioProcessor
	const double offset = info.converter.ToRf(_converter.ToTuner(_frequency)) - info.centerFrequency;
	// Hz: the engine moves the band until it touches the end of the span, with a rounding error
	constexpr double kTolerance = 1;
	_status.isSpanNarrow = _spanWidth / 2 - std::abs(offset) < kMetopAhrptNeededReach - kTolerance;
	_chain->Process(block.Samples(), offset, info.time);
	PublishStatus();
}

void MetopAhrptProcessor::TakeFrame(const MetopAhrptFrame& frame, uint64_t lostBefore,
	std::chrono::system_clock::time_point time)
{
	_meter.AddFrame(frame, lostBefore);
	if (!frame.isGood)
		return;
	if (_recording.ShouldBegin())
	{
		_recording.Begin({
			.sampleRate = MetopAhrptDecoder::kSampleRate / MetopAhrptDecoder::kFrameSamples,
			.frameBytes = static_cast<int>(MetopAhrptFrame::kBytes),
			.centerFrequency = _frequency,
			.time = time,
		});
		_status.receivedFrames = 0;
		_status.lostFrames = 0;
	}
	else if (_recording.IsFileOpen())
		_status.lostFrames += lostBefore;
	if (!_recording.IsFileOpen())
		return;
	if (_writer.Write(std::as_bytes(std::span(frame.bytes))))
		++_status.receivedFrames;
	else
		++_status.lostFrames;
}

void MetopAhrptProcessor::StreamEnded(dsp::RunEnd end)
{
	// Not if the restart that was announced has been given up
	if (_chain)
	{
		_chain->Finish();
		_status.decoding = _chain->Health();
		_chain.reset();
	}
	_isRestarting = end == dsp::RunEnd::Restarting;
	if (!_isRestarting)
		_recording.EndRun();
	_meter.EndRun();
	_status.isRunning = false;
	_status.isSpanNarrow = false;
	PublishStatus();
}

void MetopAhrptProcessor::PublishStatus()
{
	_status.readings = _meter.Read();
	_status.recording = _recording.Progress();
	if (_chain)
		_status.decoding = _chain->Health();
	_publishedStatus.Write(_status);
}

} // namespace modules
