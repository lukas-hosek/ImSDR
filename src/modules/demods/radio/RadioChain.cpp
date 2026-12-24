// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioChain.hpp"

#include "base/Decibels.hpp"
#include "dsp/Magnitude.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace modules
{

// Hz: how far the filter of an FM station needs to fall off
constexpr double kWfmTransition = 30'000;
// The widest filter, which may sit anywhere in the channel's passband
constexpr double kWfmPassband = (250'000 + kWfmTransition) / 2;
constexpr double kNarrowPassband = 20'000;
constexpr double kNarrowTransition = 300;
constexpr double kCwTransition = 100;
// Longer than the longest filter, so that nothing of the signal before is left
constexpr int kSettlingPieces = 12;
// How long the signal may be too weak before the squelch closes. Speech has gaps, and in SSB and CW nothing is sent in
// them.
constexpr double kCarrierSquelchHold = 0.05;
constexpr double kSidebandSquelchHold = 0.5;

// Of the noise reduction
constexpr dsp::NoiseReductionStrength kLowNoiseReduction = {.overSubtraction = 1, .floorDb = -12};
constexpr dsp::NoiseReductionStrength kHighNoiseReduction = {.overSubtraction = 2, .floorDb = -20};

static bool UsesAutomaticGain(RadioMode mode) { return mode != RadioMode::Wfm && mode != RadioMode::Nfm; }

// Not for FM, whose demodulator ignores the amplitude, so that pulses weaker than the carrier hardly change the audio
static bool UsesNoiseBlanker(RadioMode mode) { return mode != RadioMode::Wfm && mode != RadioMode::Nfm; }

static std::optional<dsp::NoiseReductionStrength> GetNoiseReduction(NoiseReduction noiseReduction)
{
	switch (noiseReduction)
	{
	case NoiseReduction::Off:
		break;
	case NoiseReduction::Low:
		return kLowNoiseReduction;
	case NoiseReduction::High:
		return kHighNoiseReduction;
	}
	return std::nullopt;
}

// In kCtcssTones. LimitRadioSettings has already moved the tone to one of them.
static std::optional<size_t> FindCtcssTone(std::optional<double> tone)
{
	if (!tone)
		return std::nullopt;
	const auto found = std::ranges::find(dsp::kCtcssTones, *tone);
	if (found == dsp::kCtcssTones.end())
		return std::nullopt;
	return static_cast<size_t>(found - dsp::kCtcssTones.begin());
}

RadioChain::RadioChain(const dsp::StreamInfo& stream)
	: _sampleRate(stream.sampleRate),
	  _pieceSamples(static_cast<size_t>(std::max(1.0, std::round(kPieceSeconds * stream.sampleRate)))),
	  _pieceLeft(_pieceSamples), _settlingPieces(kSettlingPieces),
	  _wideConverter(
		  stream.sampleRate, dsp::WfmDemodulator::kChannelRate, kWfmPassband, static_cast<int>(_pieceSamples)),
	  _wideFilter(dsp::WfmDemodulator::kChannelRate, kWfmTransition),
	  _wfm(_wideConverter.MaxOutputSamples()),
	  _rdsDemodulator(dsp::WfmDemodulator::kChannelRate, _wideConverter.MaxOutputSamples()),
	  // The noise blanker listens to the whole channel, so nothing from far away may get into it
	  _narrowConverter(stream.sampleRate, audio::kSampleRate, kNarrowPassband, audio::kSampleRate / 2.0,
		  static_cast<int>(_pieceSamples)),
	  _blanker(audio::kSampleRate),
	  _narrowFilter(audio::kSampleRate, kNarrowTransition),
	  _cwFilter(audio::kSampleRate, kCwTransition),
	  _nfm(_narrowConverter.MaxOutputSamples()),
	  _toneSquelch(audio::kSampleRate, _narrowConverter.MaxOutputSamples()), _am(audio::kSampleRate),
	  _spectralFilter(audio::kSampleRate), _peakFilter(audio::kSampleRate), _cwTone(audio::kSampleRate),
	  _gain(audio::kSampleRate), _fader(audio::kSampleRate),
	  _channel(static_cast<size_t>(std::max(_wideConverter.MaxOutputSamples(), _narrowConverter.MaxOutputSamples()))),
	  _mono(static_cast<size_t>(_narrowConverter.MaxOutputSamples())),
	  _levels(static_cast<size_t>(_narrowConverter.MaxOutputSamples()))
{
	const size_t pieceCount = (static_cast<size_t>(stream.maxBlockSamples) + _pieceSamples - 1) / _pieceSamples;
	_demodulated.Reset(
		pieceCount * static_cast<size_t>(std::max(_wfm.MaxOutputSamples(), _narrowConverter.MaxOutputSamples())));
	_audio.Reset(_demodulated.Size());
	// A block can begin and end in the middle of a piece
	_audioRuns.resize(pieceCount + 1);
}

bool RadioChain::NeedsSwitch(const RadioSettings& settings) const
{
	return settings.mode != _mode || (_mode == RadioMode::Am && settings.am.detector != _amDetector);
}

void RadioChain::Switch(const RadioSettings& settings)
{
	_mode = settings.mode;
	_amDetector = settings.am.detector;
	_isSwitching = false;
	_settlingPieces = kSettlingPieces;
	Apply(settings);
	_wfm.Reset();
	_blanker.Reset();
	_toneSquelch.Reset();
	_isToneOpen = _toneSquelch.IsOpen();
	_am.Reset();
	_spectralFilter.Reset();
	_peakFilter.Reset();
	_gain.Reset();
	_squelch.Reset();
	ForgetStation();
}

// Stereo follows another station by itself, and gradually, so that it doesn't click
void RadioChain::ForgetStation()
{
	_rdsDemodulator.Reset();
	_rdsDecoder.Reset();
}

void RadioChain::Apply(const RadioSettings& settings)
{
	_isSwitching = NeedsSwitch(settings);
	if (_isSwitching)
		return; // once the audio has faded out
	_edges = GetFilterEdges(settings);
	const ModeSettings& modeSettings = CurrentModeSettings(settings);
	_squelch.SetThreshold(modeSettings.squelch);
	const bool isSideband = _mode == RadioMode::Usb || _mode == RadioMode::Lsb || _mode == RadioMode::Cw;
	_squelch.SetHold(isSideband ? kSidebandSquelchHold : kCarrierSquelchHold);
	if (const AgcSettings* agc = CurrentAgc(settings))
	{
		_gain.SetHang(agc->hang);
		_gain.SetDecay(agc->decay);
		_gain.SetMaxGain(base::DbToAmplitude(agc->maxGain));
		_gain.SetFixedGain(agc->isOn ? std::nullopt : std::optional(base::DbToAmplitude(agc->fixedGain)));
	}
	std::optional<size_t> tone;
	bool isBlankerOn = false;
	bool isNotchOn = false;
	NoiseReduction noiseReduction = NoiseReduction::Off;
	bool isPeakFilterOn = false;
	switch (_mode)
	{
	case RadioMode::Wfm:
		_wideFilter.SetEdges(_edges.low, _edges.high);
		_wfm.SetDeEmphasis(settings.wfm.deEmphasis / 1e6);
		_wfm.SetStereo(settings.wfm.stereo);
		if (_isRdsOn && !settings.wfm.rds)
			ForgetStation();
		_isRdsOn = settings.wfm.rds;
		break;
	case RadioMode::Nfm:
		_narrowFilter.SetEdges(_edges.low, _edges.high);
		_nfm.SetChannelEdge(_edges.high);
		_nfm.SetDeEmphasis(settings.nfm.deEmphasis);
		_nfm.SetSubAudioCut(settings.nfm.cutSubAudio);
		tone = FindCtcssTone(settings.nfm.toneSquelch);
		break;
	case RadioMode::Am:
		_narrowFilter.SetEdges(_edges.low, _edges.high);
		_am.SetSynchronous(_amDetector == AmDetector::Sync);
		isBlankerOn = settings.am.noiseBlanker;
		isNotchOn = settings.am.autoNotch;
		break;
	case RadioMode::Usb:
	case RadioMode::Lsb:
		_narrowFilter.SetEdges(_edges.low, _edges.high);
		isBlankerOn = settings.ssb.noiseBlanker;
		isNotchOn = settings.ssb.autoNotch;
		noiseReduction = settings.ssb.noiseReduction;
		break;
	case RadioMode::Cw:
		_cwFilter.SetEdges(_edges.low, _edges.high);
		_cwTone.SetShift(settings.cw.pitch);
		isBlankerOn = settings.cw.noiseBlanker;
		isPeakFilterOn = settings.cw.peakFilter;
		break;
	}
	_toneSquelch.SetTone(tone);
	_blanker.SetEnabled(isBlankerOn);
	_spectralFilter.SetNotch(isNotchOn);
	_spectralFilter.SetNoiseReduction(GetNoiseReduction(noiseReduction));
	// From silence, which it fades in from within milliseconds, rather than from the signal of long ago
	if (isPeakFilterOn && !_isPeakFilterOn)
		_peakFilter.Reset();
	_isPeakFilterOn = isPeakFilterOn;
}

bool RadioChain::IsInsideSpan(double offset) const
{
	// The engine moves a band until it touches the end of the span, with a rounding error
	constexpr double kTolerance = 1;
	const double halfSpan = _sampleRate / 2 + kTolerance;
	return offset + _edges.low >= -halfSpan && offset + _edges.high <= halfSpan;
}

std::span<const audio::StereoSample> RadioChain::Process(
	std::span<const std::complex<float>> samples, double offset, const RadioSettings& settings)
{
	Apply(settings);
	size_t audioCount = 0;
	_audioRunCount = 0;
	while (!samples.empty())
	{
		if (_pieceLeft == _pieceSamples && _isSwitching && _fader.IsSilent())
			Switch(settings);
		const std::span<const std::complex<float>> part = samples.first(std::min(samples.size(), _pieceLeft));
		audioCount += static_cast<size_t>(ProcessPart(part, offset, &_demodulated[audioCount]));
		samples = samples.subspan(part.size());
		_pieceLeft -= part.size();
		if (_pieceLeft == 0)
			FinishPiece();
	}

	_audioCount = audioCount;
	const std::span<const std::complex<float>> demodulated = AudioSamples();
	_audioLevel = dsp::MeasureLevel(demodulated);
	_audioLevel.power /= 2;
	std::ranges::transform(demodulated, _audio.Data(),
		[](std::complex<float> sample) { return audio::StereoSample{sample.real(), sample.imag()}; });
	return _audio.Span().first(audioCount);
}

int RadioChain::ProcessPart(std::span<const std::complex<float>> samples, double offset, std::complex<float>* audio)
{
	const std::span<std::complex<float>> channel = CutOutChannel(samples, offset);
	_channelEnergy += dsp::MeasureLevel(channel).power * static_cast<double>(channel.size());
	_channelSamples += channel.size();
	const int count = Demodulate(channel, audio);
	const bool isOn = _isSquelchOpen && _isToneOpen && _settlingPieces == 0 && !_isSwitching;
	const bool wasSilent = _fader.IsSilent();
	_fader.Process(std::span(audio, static_cast<size_t>(count)), isOn);
	AddAudioRun(static_cast<size_t>(count), isOn || !wasSilent);
	return count;
}

void RadioChain::AddAudioRun(size_t samples, bool isOpen)
{
	if (_audioRunCount > 0 && _audioRuns[_audioRunCount - 1].isOpen == isOpen)
		_audioRuns[_audioRunCount - 1].samples += samples;
	else
		_audioRuns[_audioRunCount++] = {samples, isOpen};
}

std::span<std::complex<float>> RadioChain::CutOutChannel(std::span<const std::complex<float>> samples, double offset)
{
	const bool isWide = _mode == RadioMode::Wfm;
	dsp::DownConverter& converter = isWide ? _wideConverter : _narrowConverter;
	converter.SetCenter(offset);
	const int count = converter.Process(samples, _channel.Data());
	const std::span<std::complex<float>> channel = _channel.Span().first(static_cast<size_t>(count));
	// The audio has to stay as long as the signal, also while it is silent
	if (!IsInsideSpan(offset))
		std::ranges::fill(channel, 0.0f);
	// Before the filter, which would spread each pulse. Off, it only delays.
	if (UsesNoiseBlanker(_mode))
		_blanker.Process(channel);
	(isWide ? _wideFilter : _mode == RadioMode::Cw ? _cwFilter : _narrowFilter).Process(channel);
	return channel;
}

int RadioChain::Demodulate(std::span<std::complex<float>> channel, std::complex<float>* audio)
{
	if (_mode == RadioMode::Wfm)
	{
		const int count = _wfm.Process(channel, audio);
		if (_isRdsOn)
			_rdsDecoder.Process(_rdsDemodulator.Process(_wfm.Multiplex()));
		return count;
	}

	const std::span<float> mono = _mono.Span().first(channel.size());
	const std::span<float> levels = _levels.Span().first(channel.size());
	switch (_mode)
	{
	case RadioMode::Wfm:
		break;
	case RadioMode::Nfm:
		_nfm.Process(channel, mono.data());
		_toneSquelch.Process(_nfm.Demodulated());
		break;
	case RadioMode::Am:
		_am.Process(channel, mono.data(), levels.data());
		break;
	case RadioMode::Cw:
		if (_isPeakFilterOn)
			_peakFilter.Process(channel);
		// The signal is at 0 Hz, which can't be heard
		_cwTone.Process(channel, channel.data());
		[[fallthrough]];
	case RadioMode::Usb:
	case RadioMode::Lsb:
		if (_mode != RadioMode::Cw)
			_spectralFilter.Process(channel);
		// Only one sideband is left, so the real part is the whole signal
		std::ranges::transform(channel, mono.begin(), [](std::complex<float> sample) { return sample.real(); });
		std::ranges::transform(channel, levels.begin(), [](std::complex<float> sample) { return dsp::Magnitude(sample); });
		break;
	}
	if (UsesAutomaticGain(_mode))
		_gain.Process(mono, levels);
	const std::span<std::complex<float>> output(audio, channel.size());
	std::ranges::transform(mono, output.begin(), [](float sample) { return std::complex<float>(sample); });
	// After the gain, whose levels follow the carrier and would otherwise come before the audio. The notch only
	// takes away, so the audio stays below the gain's target.
	if (_mode == RadioMode::Am)
		_spectralFilter.Process(output);
	for (std::complex<float>& sample : output)
		sample.imag(sample.real());
	return static_cast<int>(channel.size());
}

void RadioChain::FinishPiece()
{
	_pieceLeft = _pieceSamples;
	const double channelRate = _mode == RadioMode::Wfm ? dsp::WfmDemodulator::kChannelRate : audio::kSampleRate;
	const double power = _channelSamples > 0 ? _channelEnergy / static_cast<double>(_channelSamples) : 0;
	const double seconds = static_cast<double>(_channelSamples) / channelRate;
	_isSquelchOpen = _squelch.Update(static_cast<float>(power), seconds);
	_isToneOpen = _toneSquelch.IsOpen();
	_channelEnergy = 0;
	_channelSamples = 0;
	_settlingPieces = std::max(0, _settlingPieces - 1);
}

} // namespace modules
