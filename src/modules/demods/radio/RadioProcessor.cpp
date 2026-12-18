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
	_recording.Follow(control.recording);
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
	if (_recording.ShouldBegin())
		_recording.Begin({
			.format = dsp::SampleFormat::Ci16,
			.sampleRate = audio::kSampleRate,
			.centerFrequency = control.frequency,
			.time = block.Info().time,
		});
	const double tunerFrequency = control.converter.ToTuner(control.frequency);
	// As the block's own converter labels it. It may be another one if the block waited in the queue for some time.
	const double offset = block.Info().converter.ToRf(tunerFrequency) - block.Info().centerFrequency;
	_output->Write(_chain->Process(block.Samples(), offset, control.settings));
	_audioLevel.Report(_chain->AudioLevel());
	if (_recording.IsFileOpen())
		Record(control.settings.recordOnlyWhenOpen);
	PublishStatus(true);
}

// The audio before the volume. What the writer can't take is lost, and the file goes on.
void RadioProcessor::Record(bool onlyWhenOpen)
{
	const std::span<const std::complex<float>> audio = _chain->AudioSamples();
	const auto write = [this](std::span<const std::complex<float>> samples)
	{
		const std::span<int16_t> components = std::span(_recordingSamples).first(2 * samples.size());
		dsp::ConvertToCi16(samples, kRecordingFullScale, components);
		_writer.Write(std::as_bytes(components));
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

void RadioProcessor::PublishStatus(bool hasSignal)
{
	RadioStatus status{.recording = _recording.Progress()};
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
	if (end == dsp::RunEnd::Stopped)
		_recording.EndRun();
	_audioLevel.Clear();
	_spanWidth.store(0, std::memory_order_relaxed);
	PublishStatus(false);
}

} // namespace modules
