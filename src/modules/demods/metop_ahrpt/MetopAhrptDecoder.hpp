// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "bitstream/BrokenFrameDecoder.hpp"
#include "bitstream/CcsdsFrameDecoder.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "dsp/CarrierSearch.hpp"
#include "dsp/FirFilter.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/Interpolator.hpp"
#include "dsp/MarkerCorrelator.hpp"
#include "dsp/MarkerPath.hpp"
#include "dsp/PhaseTracker.hpp"
#include "dsp/PowerNormalizer.hpp"
#include "dsp/SymbolEqualizer.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptFrames.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace modules
{

// Decodes windows of Metop's AHRPT, each on its own: 2.33 million symbols of QPSK in a second, in frames of CCSDS. The
// sync marker of each frame, coded, always gives the same symbols. They are found before anything is decoded, and tell
// everything about the frame between two of them: its place, its phase, and how many samples are missing. As windows
// have nothing in common, there is no state that a fade or a lost sample could spoil, and several decoders can share
// the work.
class MetopAhrptDecoder final
{
public:
	static constexpr double kSampleRate = 14e6 / 3; // two samples for each symbol
	static constexpr double kFrameSamples = MetopAhrptFrame::kSamples;
	static constexpr size_t kWindowSamples = 360'448; // 33 frames
	// At both ends of a window, 3 frames only help with those between them. They belong to the neighbouring windows.
	static constexpr double kMarginSamples = 3 * kFrameSamples;
	static constexpr size_t kWindowStep = 294'912; // from one window to the next: 27 frames
	static constexpr size_t kSymbolCount = 512;
	static constexpr int16_t kSymbolLevel = 8'192; // of the real and the imaginary part of a symbol without noise

	struct Result
	{
		// Good or not, with their places from the start of the window. Up to half a frame of the margins is there too,
		// so that no frame is missing in both of two windows.
		MetopAhrptFrameRow frames{96};
		bool hasSignal = false; // there are markers in a row. Without them, there are no frames, and no SNR.
		float snr = 0; // Es/N0 in dB
		double pace = kFrameSamples; // samples from one frame to the next, by the sender's clock
		// Of the frames, or of whatever was received
		std::array<std::complex<int16_t>, kSymbolCount> symbols{};
	};

	MetopAhrptDecoder(); // the only place that allocates

	// Of kWindowSamples, with the carrier within 250 kHz of the middle
	void Decode(std::span<const std::complex<float>> window, Result& result);

private:
	using Complex = std::complex<float>;
	using Stretch = dsp::MarkerPath::Stretch;

	// A stretch of the signal on its own timing
	struct Row
	{
		Stretch stretch;
		size_t firstSample = 0; // in _onTime. Its symbols begin in the middle of that in _symbols.
		size_t samples = 0;
	};

	bool FindSignal(std::span<const Complex> window);
	void RemoveCarrier(std::span<const Complex> window, double frequency);
	void FindMarkers();
	bool HasSignal() const;

	static size_t PatternOf(const Stretch& stretch, ptrdiff_t frame);
	size_t ReadSamples(const Stretch& stretch, ptrdiff_t firstFrame, ptrdiff_t lastFrame,
		std::span<Complex> samples) const;
	void ReadRows();
	std::span<const Complex> SamplesOf(const Row& row) const;
	std::span<Complex> SymbolsOf(const Row& row);
	void LearnFilter();
	template <class Use>
	void ForLearningBlocks(size_t first, size_t step, const Use& use);
	void AddToSnr(const Row& row);
	Complex MarkerPhase(std::span<const Complex> symbols, size_t pattern) const;
	void ReadSoftBits(std::span<const Complex> symbols, Complex markerPhase, size_t firstBit, std::span<int16_t> first,
		std::span<int16_t> second);

	double SnrOfMarkers() const;
	void DecodeRow(const Row& row, Result& result);
	bool IsTooNoisy(const bitstream::CcsdsFrameDecoder::Result& decoded) const;
	void DecodeApart(const Stretch& stretch, size_t frame, Result& result);
	void DecodeBreak(const Stretch& left, const Stretch& right, Result& result);
	bool DecodeBetween(const Stretch& left, const Stretch& right, size_t margin, Result& result);
	void ReadSide(const Stretch& stretch, ptrdiff_t firstFrame, ptrdiff_t lastFrame, ptrdiff_t marker,
		dsp::PhaseTracker::Sides sides, size_t skippedBits, std::span<int16_t> first, std::span<int16_t> second);
	static size_t CountFrames(const Stretch& left, size_t firstMarker, const Stretch& right, size_t lastMarker);
	std::optional<Stretch> FindMarkerBetween(const Stretch& left, const Stretch& right) const;

	static bool IsWanted(double place);
	bool AddFrame(const bitstream::CcsdsFrameDecoder::Result& decoded, Result& result);
	void CopySymbols(Result& result);

	bitstream::ConvolutionalCode _code;
	std::vector<dsp::MarkerCorrelator::Pattern> _patterns;

	dsp::CarrierSearch _carrierSearch;
	dsp::FrequencyShifter _shifter;
	dsp::FirFilter _matchedFilter;
	dsp::PowerNormalizer _normalizer;
	dsp::MarkerCorrelator _correlator;
	dsp::MarkerPath _path;
	dsp::Interpolator _interpolator;
	dsp::SymbolEqualizer _equalizer;
	dsp::PhaseTracker _phase;
	bitstream::CcsdsFrameDecoder _frameDecoder;
	bitstream::BrokenFrameDecoder _brokenFrameDecoder;

	base::AlignedBuffer<Complex> _filtered; // has the delay of the matched filter
	std::span<Complex> _signal; // without the carrier, and with a power of 1
	base::AlignedBuffer<float> _scores; // of the markers, one pattern after the other
	std::span<const dsp::MarkerPath::Marker> _markers;
	std::span<const Stretch> _stretches;
	std::vector<Row> _rows;
	base::AlignedBuffer<Complex> _onTime;
	base::AlignedBuffer<Complex> _symbols;
	float _symbolLevel = 1; // of the parts of a symbol without noise
	double _signalPower = 0; // of the markers
	double _noisePower = 0;

	base::AlignedBuffer<Complex> _sideSamples; // beside a break
	base::AlignedBuffer<Complex> _sideSymbols;
	base::AlignedBuffer<int16_t> _received; // soft bits as they were sent
	std::array<base::AlignedBuffer<int16_t>, 4> _soft; // in their places
	MetopAhrptFrame _frame;
};

} // namespace modules
