// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioProcessor.hpp"

#include "dsp/SampleConversion.hpp"

#include <algorithm>

namespace modules
{

// What 1.0 of the audio becomes in a 16-bit file
constexpr float kRecordingFullScale = 32767;

void RadioProcessor::ApplySettings()
{
	if (!_control.Fetch())
		return;
	const RadioControl& control = _control.Get();
	_output->SetGain(RadioGain(control.settings));
	FollowRecordingRequest(control.recording);
}

// Each press of REC is used once, so that a recording which ended by itself never starts again
void RadioProcessor::FollowRecordingRequest(const RecordingRequest& request)
{
	if (request.on && request.id != _recordingRequestId)
	{
		EndRecordingFile(); // of the press before, if the release in between was skipped
		_recordingRequestId = request.id;
		_isRecordingWanted = true;
	}
	else if (!request.on && _isRecordingWanted)
	{
		EndRecordingFile();
		_isRecordingWanted = false;
	}
}

const RadioStatus& RadioProcessor::LatestStatus()
{
	_status.Fetch();
	return _status.Get();
}

void RadioProcessor::StreamStarted(const dsp::StreamInfo& stream)
{
	_chain.emplace(stream);
	_recordingSamples.resize(std::max(_recordingSamples.size(), 2 * _chain->MaxAudioSamples()));
	_stationFrequency = _control.Get().frequency;
	_spanWidth.store(stream.sampleRate, std::memory_order_relaxed);
}

void RadioProcessor::Process(const dsp::Block& block)
{
	const RadioControl& control = _control.Get();
	if (control.frequency != _stationFrequency)
	{
		_stationFrequency = control.frequency;
		_chain->ForgetStation();
	}
	if (_isRecordingWanted && !_isRecordingFileOpen)
		BeginRecordingFile(block);
	const double tunerFrequency = control.converter.ToTuner(control.frequency);
	// As the block's own converter labels it. It may be another one if the block waited in the queue for some time.
	const double offset = block.Info().converter.ToRf(tunerFrequency) - block.Info().centerFrequency;
	_output->Write(_chain->Process(block.Samples(), offset, control.settings));
	_audioLevel.Report(_chain->AudioLevel());
	if (_isRecordingFileOpen)
		Record(control.settings.recordOnlyWhenOpen);
	PublishStatus(true);
}

void RadioProcessor::BeginRecordingFile(const dsp::Block& block)
{
	_recording.BeginFile({
		.format = dsp::SampleFormat::Ci16,
		.sampleRate = audio::kSampleRate,
		.centerFrequency = _control.Get().frequency,
		.time = block.Info().time,
	});
	_isRecordingFileOpen = true;
	_fileRequestId = _recordingRequestId;
	_isRecordingOver = false;
}

// The audio before the volume. What the writer can't take is lost, and the file goes on.
void RadioProcessor::Record(bool onlyWhenOpen)
{
	const std::span<const std::complex<float>> audio = _chain->AudioSamples();
	const auto write = [this](std::span<const std::complex<float>> samples)
	{
		const std::span<int16_t> components = std::span(_recordingSamples).first(2 * samples.size());
		dsp::ConvertToCi16(samples, kRecordingFullScale, components);
		_recording.Write(std::as_bytes(components));
	};
	if (!onlyWhenOpen)
	{
		write(audio);
		return;
	}
	size_t start = 0;
	for (const AudioRun& run : _chain->AudioRuns())
	{
		if (run.isOpen)
			write(audio.subspan(start, run.samples));
		start += run.samples;
	}
}

void RadioProcessor::EndRecordingFile()
{
	if (!_isRecordingFileOpen)
		return;
	_recording.EndFile();
	_isRecordingFileOpen = false;
}

void RadioProcessor::PublishStatus(bool hasSignal)
{
	RadioStatus status{.recordingRequestId = _fileRequestId, .isRecordingOver = _isRecordingOver};
	if (hasSignal)
	{
		status.isStereo = _chain->IsStereo();
		status.rds = _chain->Rds();
	}
	_status.Write(status);
}

void RadioProcessor::StreamEnded(dsp::RunEnd end)
{
	// A new sample rate continues the file without the moment in between
	if (end == dsp::RunEnd::Stopped && _isRecordingFileOpen)
	{
		EndRecordingFile();
		_isRecordingWanted = false;
		_isRecordingOver = true;
	}
	_audioLevel.Clear();
	_spanWidth.store(0, std::memory_order_relaxed);
	PublishStatus(false);
}

} // namespace modules
