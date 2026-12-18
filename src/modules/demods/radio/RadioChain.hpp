// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/IAudioOut.hpp"
#include "base/AlignedBuffer.hpp"
#include "dsp/AmDemodulator.hpp"
#include "dsp/AutomaticGain.hpp"
#include "dsp/BandFilter.hpp"
#include "dsp/DownConverter.hpp"
#include "dsp/Fader.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/NfmDemodulator.hpp"
#include "dsp/NoiseBlanker.hpp"
#include "dsp/PeakFilter.hpp"
#include "dsp/RdsDecoder.hpp"
#include "dsp/RdsDemodulator.hpp"
#include "dsp/SignalLevel.hpp"
#include "dsp/SpectralFilter.hpp"
#include "dsp/Squelch.hpp"
#include "dsp/StreamReader.hpp"
#include "dsp/ToneSquelch.hpp"
#include "dsp/WfmDemodulator.hpp"
#include "modules/demods/radio/RadioSettings.hpp"

#include <complex>
#include <span>
#include <vector>

namespace modules
{

// A stretch of a radio's audio in which its squelch is open, or closed
struct AudioRun
{
	size_t samples = 0;
	bool isOpen = false; // also while the audio fades out
};

// Everything that one radio does with the signal, from the samples of the DSP stream to the audio. The chains of all
// modes are there from the start, so only the constructor allocates.
class RadioChain final
{
public:
	explicit RadioChain(const dsp::StreamInfo& stream);

	// offset: the radio's frequency, from the middle of the samples' span. While its band isn't entirely inside the
	// span, there is only silence. The settings may change from one call to the next. The audio is valid until the next
	// call, and at exactly audio::kSampleRate by the clock of the samples.
	std::span<const audio::StereoSample> Process(
		std::span<const std::complex<float>> samples, double offset, const RadioSettings& settings);
	// Of the audio of the last call: the average of both channels, and the higher peak
	const dsp::SignalLevel& AudioLevel() const { return _audioLevel; }
	// The audio of the last call again, with left and right as the real and imaginary parts, for a recording
	std::span<const std::complex<float>> AudioSamples() const { return _demodulated.Span().first(_audioCount); }
	size_t MaxAudioSamples() const { return _demodulated.Size(); } // of one call
	// The audio of the last call in stretches in which the squelch was open or closed, one after the other
	std::span<const AudioRun> AudioRuns() const { return std::span(_audioRuns).first(_audioRunCount); }
	// WFM only
	bool IsStereo() const { return _mode == RadioMode::Wfm && _wfm.IsStereo(); }
	const dsp::RdsText& Rds() const { return _rdsDecoder.Text(); }
	// After the radio was tuned: forgets what the station has sent by RDS
	void ForgetStation();

private:
	// Decisions such as opening the squelch are made after each piece. So short that they happen at once, and counted
	// from the start of the stream, so that they don't depend on the lengths of the blocks.
	static constexpr double kPieceSeconds = 0.005;

	// Some changes need new filters and leave nothing of what the demodulator knows about the signal
	bool NeedsSwitch(const RadioSettings& settings) const;
	void Switch(const RadioSettings& settings);
	void Apply(const RadioSettings& settings);
	bool IsInsideSpan(double offset) const;
	// Of one piece or a part of it. Returns how much audio it wrote.
	int ProcessPart(std::span<const std::complex<float>> samples, double offset, std::complex<float>* audio);
	void AddAudioRun(size_t samples, bool isOpen);
	std::span<std::complex<float>> CutOutChannel(std::span<const std::complex<float>> samples, double offset);
	int Demodulate(std::span<std::complex<float>> channel, std::complex<float>* audio);
	void FinishPiece();

	double _sampleRate;
	size_t _pieceSamples;
	size_t _pieceLeft; // samples until the current piece is finished
	RadioMode _mode = RadioMode::Wfm;
	AmDetector _amDetector = AmDetector::Envelope;
	bool _isSwitching = false; // fading out for that
	FilterEdges _edges;
	int _settlingPieces; // of silence left, while the filters fill with the new signal
	bool _isSquelchOpen = false;
	bool _isToneOpen = true;
	// Of the channel in the current piece
	double _channelEnergy = 0;
	size_t _channelSamples = 0;

	// WFM
	dsp::DownConverter _wideConverter;
	dsp::BandFilter _wideFilter;
	dsp::WfmDemodulator _wfm;
	bool _isRdsOn = false;
	dsp::RdsDemodulator _rdsDemodulator;
	dsp::RdsDecoder _rdsDecoder;
	// The others, at the audio's rate
	dsp::DownConverter _narrowConverter;
	dsp::NoiseBlanker _blanker;
	dsp::BandFilter _narrowFilter;
	dsp::BandFilter _cwFilter; // with steeper edges
	dsp::NfmDemodulator _nfm;
	dsp::ToneSquelch _toneSquelch;
	dsp::AmDemodulator _am;
	dsp::SpectralFilter _spectralFilter; // of AM's audio, and of the channel of SSB
	bool _isPeakFilterOn = false;
	dsp::PeakFilter _peakFilter;
	dsp::FrequencyShifter _cwTone;
	dsp::AutomaticGain _gain;

	dsp::Squelch _squelch;
	dsp::Fader _fader;
	base::AlignedBuffer<std::complex<float>> _channel;
	base::AlignedBuffer<float> _mono;
	base::AlignedBuffer<float> _levels;
	base::AlignedBuffer<std::complex<float>> _demodulated;
	base::AlignedBuffer<audio::StereoSample> _audio;
	size_t _audioCount = 0; // of the last call
	std::vector<AudioRun> _audioRuns; // one for each part of a piece, at most
	size_t _audioRunCount = 0;
	dsp::SignalLevel _audioLevel;
};

} // namespace modules
