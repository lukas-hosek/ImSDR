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
	if (_chain)
		_chain->SetSettings(settings);
}

void RadioProcessor::StreamStarted(const dsp::StreamInfo& stream)
{
	_chain.emplace(stream, _control.Get().settings);
	_spanWidth.store(stream.sampleRate, std::memory_order_relaxed);
}

void RadioProcessor::Process(const dsp::Block& block)
{
	const RadioControl& control = _control.Get();
	const double tunerFrequency = control.converter.ToTuner(control.frequency);
	// As the block's own converter labels it. It may be another one if the block waited in the queue for some time.
	_chain->SetOffset(block.Info().converter.ToRf(tunerFrequency) - block.Info().centerFrequency);
	_output->Write(_chain->Process(block.Samples()));
	_audioLevel.Report(_chain->AudioLevel());
}

void RadioProcessor::StreamEnded(dsp::RunEnd)
{
	_audioLevel.Clear();
	_spanWidth.store(0, std::memory_order_relaxed);
}

} // namespace modules
