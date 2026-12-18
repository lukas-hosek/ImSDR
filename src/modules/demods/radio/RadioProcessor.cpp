// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioProcessor.hpp"

namespace modules
{

void RadioProcessor::ApplySettings()
{
	if (!_control.Fetch())
		return;
	const RadioSettings& settings = _control.Get().settings;
	_output->SetGain(RadioGain(settings));
}

const RadioStatus& RadioProcessor::LatestStatus()
{
	_status.Fetch();
	return _status.Get();
}

void RadioProcessor::StreamStarted(const dsp::StreamInfo& stream)
{
	_chain.emplace(stream);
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
	const double tunerFrequency = control.converter.ToTuner(control.frequency);
	// As the block's own converter labels it. It may be another one if the block waited in the queue for some time.
	const double offset = block.Info().converter.ToRf(tunerFrequency) - block.Info().centerFrequency;
	_output->Write(_chain->Process(block.Samples(), offset, control.settings));
	_audioLevel.Report(_chain->AudioLevel());
	_status.Write({.isStereo = _chain->IsStereo(), .rds = _chain->Rds()});
}

void RadioProcessor::StreamEnded(dsp::RunEnd)
{
	_audioLevel.Clear();
	_spanWidth.store(0, std::memory_order_relaxed);
	_status.Write({});
}

} // namespace modules
