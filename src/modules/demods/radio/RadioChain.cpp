// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioChain.hpp"

#include <algorithm>

namespace modules
{

// Hz: how far the filter of an FM station needs to fall off
constexpr double kWfmTransition = 30'000;
constexpr double kWfmPassband = (kWfmFilterWidths.back() + kWfmTransition) / 2;

RadioChain::RadioChain(const dsp::StreamInfo& stream, const RadioSettings& settings)
	: _sampleRate(stream.sampleRate),
	  _downConverter(stream.sampleRate, dsp::WfmDemodulator::kChannelRate, kWfmPassband, stream.maxBlockSamples),
	  _filter(dsp::WfmDemodulator::kChannelRate, kWfmTransition, _downConverter.MaxOutputSamples()),
	  _demodulator(_downConverter.MaxOutputSamples()),
	  _channel(static_cast<size_t>(_downConverter.MaxOutputSamples())),
	  _demodulated(static_cast<size_t>(_demodulator.MaxOutputSamples())),
	  _audio(static_cast<size_t>(_demodulator.MaxOutputSamples()))
{
	SetSettings(settings);
}

void RadioChain::SetSettings(const RadioSettings& settings)
{
	_highEdge = settings.wfm.filterWidth / 2;
	_lowEdge = -_highEdge;
	_filter.SetEdges(_lowEdge, _highEdge);
	_demodulator.SetDeEmphasis(settings.wfm.deEmphasis / 1e6);
}

bool RadioChain::IsInsideSpan() const
{
	// The engine moves a band until it touches the end of the span, with a rounding error
	constexpr double kTolerance = 1;
	const double halfSpan = _sampleRate / 2 + kTolerance;
	return _offset + _lowEdge >= -halfSpan && _offset + _highEdge <= halfSpan;
}

std::span<const audio::StereoSample> RadioChain::Process(std::span<const std::complex<float>> samples)
{
	_downConverter.SetCenter(_offset);
	const int channelCount = _downConverter.Process(samples, _channel.Data());
	const std::span<std::complex<float>> channel = _channel.Span().first(static_cast<size_t>(channelCount));
	// The audio has to stay as long as the signal, also while it is silent
	if (!IsInsideSpan())
		std::ranges::fill(channel, 0.0f);
	_filter.Process(channel);

	const int audioCount = _demodulator.Process(channel, _demodulated.Data());
	const std::span<const std::complex<float>> demodulated = _demodulated.Span().first(static_cast<size_t>(audioCount));
	_audioLevel = dsp::MeasureLevel(demodulated);
	_audioLevel.power /= 2;
	std::ranges::transform(demodulated, _audio.Data(),
		[](std::complex<float> sample) { return audio::StereoSample{sample.real(), sample.imag()}; });
	return _audio.Span().first(demodulated.size());
}

} // namespace modules
