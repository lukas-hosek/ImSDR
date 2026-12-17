// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/IAudioOut.hpp"
#include "base/AlignedBuffer.hpp"
#include "dsp/BandFilter.hpp"
#include "dsp/DownConverter.hpp"
#include "dsp/SignalLevel.hpp"
#include "dsp/StreamReader.hpp"
#include "dsp/WfmDemodulator.hpp"
#include "modules/demods/radio/RadioSettings.hpp"

#include <complex>
#include <span>

namespace modules
{

// Everything that one radio does with the signal, from the samples of the DSP stream to the audio.
// Only the constructor allocates.
class RadioChain final
{
public:
	RadioChain(const dsp::StreamInfo& stream, const RadioSettings& settings);

	// At any time between two calls of Process()
	void SetSettings(const RadioSettings& settings);
	// The radio's frequency, from the middle of the samples' span. While its band isn't entirely inside the span, there
	// is only silence.
	void SetOffset(double hz) { _offset = hz; }

	// Valid until the next call. At exactly audio::kSampleRate, by the clock of the samples.
	std::span<const audio::StereoSample> Process(std::span<const std::complex<float>> samples);
	// Of the audio of the last call: the average of both channels, and the higher peak
	const dsp::SignalLevel& AudioLevel() const { return _audioLevel; }

private:
	bool IsInsideSpan() const;

	double _sampleRate;
	double _offset = 0;
	double _lowEdge = 0;
	double _highEdge = 0;

	dsp::DownConverter _downConverter;
	dsp::BandFilter _filter;
	dsp::WfmDemodulator _demodulator;
	base::AlignedBuffer<std::complex<float>> _channel;
	base::AlignedBuffer<std::complex<float>> _demodulated;
	base::AlignedBuffer<audio::StereoSample> _audio;
	dsp::SignalLevel _audioLevel;
};

} // namespace modules
