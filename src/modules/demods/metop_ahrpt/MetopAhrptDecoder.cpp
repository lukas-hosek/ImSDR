// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"

#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>

namespace modules
{

using base::Float8;

// Of the signal
constexpr double kRollOff = 0.6;
constexpr double kMostCarrierOffset = 250e3; // Hz, on both sides
constexpr std::array<bitstream::ConvolutionalCode::Places, 3> kPuncturing = {{{0, 1}, {-1, 3}, {2, -1}}};
constexpr size_t kPeriodBits = kPuncturing.size();
constexpr size_t kPeriodSymbols = 2;
constexpr double kBitSamples = 4 / 3.0;
constexpr size_t kFrameBits = 8 * MetopAhrptFrame::kBytes;
constexpr size_t kFrameStep = kFrameBits % kPeriodBits; // in the puncturing
constexpr size_t kMarkerBits = bitstream::CcsdsFrameDecoder::kMarkerBits;
constexpr int kFrameVersion = 1; // the two bits after the marker, in every frame of this format

// Of the decoder
constexpr size_t kCarrierFftSize = 4'096; // at one sample for each symbol
constexpr size_t kMatchedTaps = 21;
// About an eighth of a frame, on each side of a sample
constexpr size_t kPowerReach =
	static_cast<size_t>(MetopAhrptDecoder::kFrameSamples / 8) / dsp::PowerNormalizer::kBlockSamples;
constexpr float kMarkerLevel = 3.5f; // of the correlation, in a weak signal
// The best places in noise have about this score. The markers of a signal together have to exceed it by kSignalScore,
// which happens in noise once in many hours. A strong signal does so with three markers in a row. Fewer never do,
// whatever their score, as an impulse can have a high one too.
constexpr double kNoiseScore = 3;
constexpr double kSignalScore = 28;
constexpr double kMostScore = kNoiseScore + kSignalScore / 2; // of one marker
constexpr size_t kInterpolatorLength = 16;
constexpr size_t kEqualizerReach = 6; // symbols
// The equalizer learns from whole blocks of so many symbols, evenly spread. Its first rounds only have to get the
// decisions right, for which a quarter of a window is enough. In the last one, the noise in the filter counts.
constexpr size_t kLearningBlock = 1024;
constexpr int kRoughRounds = 4; // with fewer, a spur nearly as strong as the signal is too much
constexpr size_t kRoughSymbols = 32'768; // at least
constexpr double kLeastLearningFrames = 8;
constexpr size_t kPhaseBlock = 64; // symbols
constexpr size_t kPhaseReach = 4; // blocks
constexpr size_t kMostFramesInBreak = 7;
constexpr size_t kMostFramesBesideBreak = 6;
constexpr size_t kMostStretches = 34; // one for each marker of a window
// The filter makes symbols whose parts are 1. Without it, they are those of a signal with a power of 1.
constexpr float kSoftLevel = 128;
constexpr float kSymbolLimit = 4; // times the level of a symbol

// Two samples for each symbol, from the start of a period of the puncturing to its end
static constexpr size_t SamplesFor(size_t bits)
{
	return (bits + kPeriodBits - 1) / kPeriodBits * kPeriodSymbols * dsp::SymbolEqualizer::kSamplesPerSymbol;
}

// The symbols of the coded marker for each place in the puncturing where a frame can begin, from the first symbol of
// the period on. Those of the first six bits aren't known, as they depend on the bits before the marker.
static std::vector<dsp::MarkerCorrelator::Pattern> MakeMarkerPatterns(const bitstream::ConvolutionalCode& code)
{
	constexpr auto& kMarker = bitstream::CcsdsFrameDecoder::kMarker;
	std::array<uint8_t, kMarker.size()> first;
	std::array<uint8_t, kMarker.size()> second;
	code.Encode(kMarker, 0, first, second);
	std::vector<dsp::MarkerCorrelator::Pattern> patterns(kPeriodBits);
	for (size_t shift = 0; shift < kPeriodBits; ++shift)
	{
		patterns[shift].resize(SamplesFor(shift + kMarkerBits) / dsp::SymbolEqualizer::kSamplesPerSymbol);
		for (size_t bit = bitstream::ConvolutionalCode::kMemory; bit < kMarkerBits; ++bit)
		{
			const auto add = [&](std::span<const uint8_t> coded, int place)
			{
				if (place < 0)
					return;
				const size_t sentBit = (shift + bit) / kPeriodBits * code.PeriodSentBits() + static_cast<size_t>(place);
				const float sign = (coded[bit / 8] >> (7 - bit % 8) & 1) != 0 ? -1.0f : 1.0f;
				patterns[shift][sentBit / 2] += sentBit % 2 == 0 ? std::complex(sign, 0.0f) : std::complex(0.0f, sign);
			};
			add(first, kPuncturing[(shift + bit) % kPeriodBits].first);
			add(second, kPuncturing[(shift + bit) % kPeriodBits].second);
		}
	}
	return patterns;
}

MetopAhrptDecoder::MetopAhrptDecoder()
	: _code(0171, 0133, kPuncturing), _patterns(MakeMarkerPatterns(_code)),
	  _carrierSearch(4, kMostCarrierOffset / kSampleRate, kCarrierFftSize), _shifter(kSampleRate),
	  _matchedFilter(kMatchedTaps), _normalizer(kPowerReach, kWindowSamples),
	  _correlator(_patterns, kMarkerLevel),
	  _path({.frameSamples = kFrameSamples, .offsets = {0, kBitSamples, 2 * kBitSamples}, .patternStep = kFrameStep},
		  kWindowSamples),
	  _interpolator(kInterpolatorLength), _equalizer(kEqualizerReach),
	  _phase(4, kPhaseBlock, kPhaseReach, kWindowSamples / dsp::SymbolEqualizer::kSamplesPerSymbol + kPhaseBlock),
	  _frameDecoder(_code, MetopAhrptFrame::kCodewords),
	  _brokenFrameDecoder(_code, MetopAhrptFrame::kCodewords, kMostFramesInBreak),
	  _filtered(kWindowSamples + kMatchedTaps / 2), _scores(kPeriodBits * kWindowSamples)
{
	const std::vector<float> taps = dsp::DesignRootRaisedCosine(kRollOff, 2, kMatchedTaps);
	_matchedFilter.SetCoefficients(std::vector<Complex>(taps.begin(), taps.end()));
	// Each row goes on a little beyond its last frame
	const size_t rowEnd = SamplesFor(kPeriodBits + kMarkerBits + bitstream::ConvolutionalCode::kMemory);
	_onTime.Reset(kWindowSamples + kMostStretches * rowEnd);
	_symbols.Reset(_onTime.Size() / dsp::SymbolEqualizer::kSamplesPerSymbol);
	_sideSamples.Reset(SamplesFor(kMostFramesBesideBreak * kFrameBits) + rowEnd);
	_sideSymbols.Reset(_sideSamples.Size() / dsp::SymbolEqualizer::kSamplesPerSymbol);
	_received.Reset(_sideSamples.Size());
	for (base::AlignedBuffer<int16_t>& soft : _soft)
		soft.Reset(kMostFramesBesideBreak * kFrameBits + kMarkerBits);
	_rows.reserve(kMostStretches);
}

void MetopAhrptDecoder::Decode(std::span<const Complex> window, Result& result)
{
	assert(window.size() == kWindowSamples);
	result.frames.Clear();
	result.hasSignal = FindSignal(window);
	_rows.clear();
	if (result.hasSignal)
	{
		ReadRows();
		LearnFilter();
		_signalPower = 0;
		_noisePower = 0;
		for (const Row& row : _rows)
		{
			const std::span<Complex> symbols = SymbolsOf(row);
			_equalizer.Equalize(SamplesOf(row), symbols);
			AddToSnr(row);
			_phase.Measure(symbols, {});
			_phase.TurnBack(symbols);
			DecodeRow(row, result);
		}
		for (size_t i = 0; i + 1 < _stretches.size(); ++i)
			DecodeBreak(_stretches[i], _stretches[i + 1], result);
		result.snr = static_cast<float>(10 * std::log10(SnrOfMarkers()));
		result.pace = _stretches.front().pace;
	}
	CopySymbols(result);
}

// The signal

// A spur can look like a carrier too. Only the right one has markers.
bool MetopAhrptDecoder::FindSignal(std::span<const Complex> window)
{
	for (const double frequency : _carrierSearch.Find(window))
	{
		RemoveCarrier(window, frequency);
		FindMarkers();
		if (HasSignal())
			return true;
	}
	// The display shows what is received all the same, for which a part of it is enough
	RemoveCarrier(window.first(16 * kSymbolCount), 0);
	return false;
}

void MetopAhrptDecoder::RemoveCarrier(std::span<const Complex> window, double frequency)
{
	constexpr size_t kDelay = kMatchedTaps / 2;
	_shifter.SetShift(-frequency * kSampleRate);
	_shifter.Process(window, _filtered.Data());
	const std::span<Complex> filtered = _filtered.Span().first(window.size() + kDelay);
	std::ranges::fill(filtered.subspan(window.size()), Complex());
	_matchedFilter.Reset();
	_matchedFilter.Process(filtered);
	_signal = filtered.subspan(kDelay);
	_normalizer.Process(_signal);
}

void MetopAhrptDecoder::FindMarkers()
{
	_correlator.Score(_signal, _scores.Span());
	const std::span<dsp::MarkerPath::Marker> markers = _path.Find(_scores.Span());
	for (dsp::MarkerPath::Marker& marker : markers)
		marker.place += _correlator.FindOffset(_signal, marker.pattern, marker.patternPlace);
	_markers = markers;
	_stretches = _path.FindStretches(markers);
}

bool MetopAhrptDecoder::HasSignal() const
{
	return std::ranges::any_of(_stretches,
		[this](const Stretch& stretch)
		{
			double sum = 0;
			for (const dsp::MarkerPath::Marker& marker :
				_markers.subspan(stretch.first, stretch.last - stretch.first + 1))
				sum += std::min<double>(marker.score, kMostScore) - kNoiseScore;
			return sum > kSignalScore;
		});
}

// Symbols

size_t MetopAhrptDecoder::PatternOf(const Stretch& stretch, ptrdiff_t frame)
{
	constexpr auto kPeriod = static_cast<ptrdiff_t>(kPeriodBits);
	const ptrdiff_t pattern = static_cast<ptrdiff_t>(stretch.pattern) + frame * static_cast<ptrdiff_t>(kFrameStep);
	return static_cast<size_t>((pattern % kPeriod + kPeriod) % kPeriod);
}

// Reads the signal from one marker of a stretch to another one, that one included. The samples begin with the period of
// the puncturing in which the first one begins. Beyond the stretch, its timing goes on.
size_t MetopAhrptDecoder::ReadSamples(const Stretch& stretch, ptrdiff_t firstFrame, ptrdiff_t lastFrame,
	std::span<Complex> samples) const
{
	const size_t pattern = PatternOf(stretch, firstFrame);
	const size_t count = SamplesFor(static_cast<size_t>(lastFrame - firstFrame) * kFrameBits + pattern + kMarkerBits
		+ bitstream::ConvolutionalCode::kMemory);
	const double step = stretch.pace / kFrameSamples;
	const double offset = static_cast<double>(pattern) * kBitSamples * step;
	_interpolator.Read(_signal, stretch.PlaceOf(static_cast<double>(firstFrame)) - offset, step, samples.first(count));
	return count;
}

void MetopAhrptDecoder::ReadRows()
{
	size_t used = 0;
	for (const Stretch& stretch : _stretches)
	{
		if (stretch.last == stretch.first)
			continue;
		const size_t samples = ReadSamples(stretch, static_cast<ptrdiff_t>(stretch.first),
			static_cast<ptrdiff_t>(stretch.last), _onTime.Span().subspan(used));
		_rows.push_back({.stretch = stretch, .firstSample = used, .samples = samples});
		used += samples;
	}
}

std::span<const MetopAhrptDecoder::Complex> MetopAhrptDecoder::SamplesOf(const Row& row) const
{
	return _onTime.Span().subspan(row.firstSample, row.samples);
}

std::span<MetopAhrptDecoder::Complex> MetopAhrptDecoder::SymbolsOf(const Row& row)
{
	constexpr size_t kSamplesPerSymbol = dsp::SymbolEqualizer::kSamplesPerSymbol;
	return _symbols.Span().subspan(row.firstSample / kSamplesPerSymbol, row.samples / kSamplesPerSymbol);
}

// From its own decisions, which get better from round to round
void MetopAhrptDecoder::LearnFilter()
{
	_equalizer.Reset();
	_symbolLevel = std::numbers::sqrt2_v<float> / 2;
	size_t samples = 0;
	for (const Row& row : _rows)
		samples += row.samples;
	if (static_cast<double>(samples) < kLeastLearningFrames * kFrameSamples)
		return;
	_symbolLevel = 1;
	const size_t symbols = samples / dsp::SymbolEqualizer::kSamplesPerSymbol;
	const size_t roughStep = symbols >= 4 * kRoughSymbols ? 4 : symbols >= 2 * kRoughSymbols ? 2 : 1;
	const size_t lastStep = (roughStep + 1) / 2;
	const auto addSamples = [this](std::span<const Complex> block, std::span<Complex>) { _equalizer.AddSamples(block); };
	const auto addDecisions = [this](std::span<const Complex> block, std::span<Complex> decided)
	{
		_equalizer.Equalize(block, decided);
		_phase.Measure(decided, {});
		_phase.Decide(decided);
		_equalizer.AddSymbols(block, decided);
	};
	ForLearningBlocks(0, roughStep, addSamples);
	for (int round = 0; round < kRoughRounds; ++round)
	{
		ForLearningBlocks(0, roughStep, addDecisions);
		_equalizer.Learn();
	}
	if (lastStep < roughStep)
		ForLearningBlocks(lastStep, roughStep, addSamples);
	ForLearningBlocks(0, lastStep, addDecisions);
	_equalizer.Learn();
}

// Calls use(samples, symbols) for every so many blocks of all rows, counted from the first one on
template <class Use>
void MetopAhrptDecoder::ForLearningBlocks(size_t first, size_t step, const Use& use)
{
	constexpr size_t kBlockSamples = kLearningBlock * dsp::SymbolEqualizer::kSamplesPerSymbol;
	size_t number = 0;
	for (const Row& row : _rows)
	{
		const std::span<const Complex> samples = SamplesOf(row);
		const std::span<Complex> symbols = SymbolsOf(row);
		for (size_t i = 0; i < symbols.size() / kLearningBlock; ++i, ++number)
		{
			if (number % step == first)
				use(samples.subspan(i * kBlockSamples, kBlockSamples), symbols.subspan(i * kLearningBlock, kLearningBlock));
		}
	}
}

// From the symbols of the markers, which are known. So it is right however weak the signal is.
void MetopAhrptDecoder::AddToSnr(const Row& row)
{
	const std::span<const Complex> symbols = SymbolsOf(row);
	const Stretch& stretch = row.stretch;
	const size_t firstBit = PatternOf(stretch, static_cast<ptrdiff_t>(stretch.first));
	for (size_t frame = stretch.first; frame <= stretch.last; ++frame)
	{
		const size_t bit = firstBit + (frame - stretch.first) * kFrameBits;
		const std::span<const Complex> own = symbols.subspan(bit / kPeriodBits * kPeriodSymbols);
		const dsp::MarkerCorrelator::Pattern& pattern = _patterns[bit % kPeriodBits];
		const auto isKnown = [](Complex symbol) { return symbol.real() != 0 && symbol.imag() != 0; };
		Complex sum;
		int count = 0;
		for (size_t i = 0; i < pattern.size(); ++i)
		{
			if (!isKnown(pattern[i]))
				continue;
			sum += std::conj(pattern[i]) * own[i];
			++count;
		}
		const Complex gain = sum / static_cast<float>(2 * count);
		double rest = 0;
		for (size_t i = 0; i < pattern.size(); ++i)
			rest += isKnown(pattern[i]) ? static_cast<double>(std::norm(own[i] - gain * pattern[i])) : 0;
		rest /= count - 1;
		_signalPower += 2 * static_cast<double>(std::norm(gain)) - rest / count;
		_noisePower += rest;
	}
}

// As a ratio of powers, from all rows so far
double MetopAhrptDecoder::SnrOfMarkers() const
{
	constexpr double kLeastPower = 1e-9; // of the noise too, or the SNR could be infinite
	return std::max(_signalPower, kLeastPower) / std::max(_noisePower, kLeastPower);
}

// How a marker is turned. The symbols begin with the period of the puncturing in which it begins.
MetopAhrptDecoder::Complex MetopAhrptDecoder::MarkerPhase(std::span<const Complex> symbols, size_t pattern) const
{
	Complex sum;
	for (size_t i = 0; i < _patterns[pattern].size(); ++i)
		sum += std::conj(_patterns[pattern][i]) * symbols[i];
	return sum;
}

// firstBit: that of the first result, from the first symbol on
void MetopAhrptDecoder::ReadSoftBits(std::span<const Complex> symbols, Complex markerPhase, size_t firstBit,
	std::span<int16_t> first, std::span<int16_t> second)
{
	const size_t shift = firstBit % kPeriodBits;
	const size_t count = SamplesFor(shift + first.size()); // a sample for each part of a symbol
	const std::span<const Complex> sent = symbols.subspan(firstBit / kPeriodBits * kPeriodSymbols, count / 2);
	const std::span<int16_t> received = _received.Span().first(count);
	// The phase tracker leaves a turn by a multiple of 90 degrees
	const auto quarters = static_cast<int>(std::lround(std::arg(markerPhase) * 2 / std::numbers::pi_v<float>));
	constexpr std::array<Complex, 4> kTurns = {Complex(1, 0), Complex(0, -1), Complex(-1, 0), Complex(0, 1)};
	const Complex factor = kTurns[static_cast<size_t>(quarters & 3)] * (kSoftLevel / _symbolLevel);
	const Float8 factors = Float8::Repeat(factor);
	const Float8 most(bitstream::SoftBits::kMost);
	const auto store = [&](Float8 values, int16_t* destination)
	{
		Max(Min(ComplexMultiply(values, factors), most), Float8() - most).Store(destination);
	};
	size_t i = 0;
	for (; i + Float8::kSize <= count; i += Float8::kSize)
		store(Float8::Load(&sent[i / 2]), &received[i]);
	if (i < count)
	{
		std::array<Complex, Float8::kComplexSize> rest{};
		std::ranges::copy(sent.subspan(i / 2), rest.begin());
		std::array<int16_t, Float8::kSize> values;
		store(Float8::Load(rest.data()), values.data());
		std::copy_n(values.begin(), count - i, &received[i]);
	}
	for (int16_t& soft : received)
		soft |= 1; // 0 is only for what wasn't sent
	_code.Depuncture(received, shift, first, second);
}

// Frames

void MetopAhrptDecoder::DecodeRow(const Row& row, Result& result)
{
	const std::span<const Complex> symbols = SymbolsOf(row);
	const Stretch& stretch = row.stretch;
	const size_t firstBit = PatternOf(stretch, static_cast<ptrdiff_t>(stretch.first));
	for (size_t number = stretch.first; number < stretch.last; ++number)
	{
		const double place = stretch.PlaceOf(static_cast<double>(number));
		if (!IsWanted(place))
			continue;
		const size_t bit = firstBit + (number - stretch.first) * kFrameBits;
		const auto phaseAt = [&](size_t markerBit)
		{
			return MarkerPhase(symbols.subspan(markerBit / kPeriodBits * kPeriodSymbols), markerBit % kPeriodBits);
		};
		const std::span<int16_t> first = _soft[0].Span().first(kFrameBits + kMarkerBits);
		const std::span<int16_t> second = _soft[1].Span().first(kFrameBits + kMarkerBits);
		// Both markers have a say, in case one is weak
		ReadSoftBits(symbols, phaseAt(bit) + phaseAt(bit + kFrameBits), bit, first, second);
		_frame.place = place;
		_frame.pattern = bit % kPeriodBits;
		const bitstream::CcsdsFrameDecoder::Result decoded = _frameDecoder.Decode({first, second}, {}, _frame.bytes);
		if (!AddFrame(decoded, result) && !IsTooNoisy(decoded))
			DecodeApart(stretch, number, result);
	}
}

// Whether a frame that couldn't be corrected has so many wrong bits that no other way to read it helps, and no more than
// the noise explains. With samples missing in it, it has more.
bool MetopAhrptDecoder::IsTooNoisy(const bitstream::CcsdsFrameDecoder::Result& decoded) const
{
	constexpr double kMostWrong = 0.06; // of all bits. Of the frames beyond it, 1 in 800 can be corrected after all.
	constexpr double kTolerance = 1.2;
	const double wrong =
		static_cast<double>(decoded.wrongBits) / std::max(static_cast<double>(decoded.receivedBits), 1.0);
	const double expected = std::erfc(std::sqrt(SnrOfMarkers() / 2)) / 2;
	return wrong >= kMostWrong && wrong < kTolerance * expected;
}

// Decodes a frame once more, with the timing of each side taken from its own marker alone. A single lost sample, or one
// near it, can be too little to be seen as a break.
void MetopAhrptDecoder::DecodeApart(const Stretch& stretch, size_t frame, Result& result)
{
	constexpr double kMostDistance = 1.5; // samples
	std::array<Stretch, 2> sides = {stretch, stretch};
	for (size_t i = 0; i < sides.size(); ++i)
	{
		const size_t number = frame + i;
		sides[i].first = sides[i].last = number;
		sides[i].place = _markers[number].place - static_cast<double>(number) * stretch.pace;
		if (std::abs(sides[i].place - stretch.place) > kMostDistance)
			return;
	}
	DecodeBetween(sides[0], sides[1], 0, result);
}

void MetopAhrptDecoder::DecodeBreak(const Stretch& left, const Stretch& right, Result& result)
{
	if (!IsWanted(right.PlaceOf(static_cast<double>(right.first)) - kFrameSamples / 2)
		&& !IsWanted(left.PlaceOf(static_cast<double>(left.last)) + kFrameSamples / 2))
		return;
	const bool isComplete = DecodeBetween(left, right, 0, result);
	if (!isComplete)
	{
		const std::optional<Stretch> middle = FindMarkerBetween(left, right);
		// With a false one, more frames seem to be lost than without it
		if (middle && CountFrames(left, left.last, *middle, middle->first)
				+ CountFrames(*middle, middle->last, right, right.first)
			== CountFrames(left, left.last, right, right.first))
		{
			DecodeBetween(left, *middle, 0, result);
			DecodeBetween(*middle, right, 0, result);
		}
	}
	// If a frame beside the break failed too, its marker may have been counted to the wrong side
	const auto hasFrame = [&result](const Stretch& stretch, size_t number)
	{
		const double place = stretch.PlaceOf(static_cast<double>(number));
		return stretch.last == stretch.first || !IsWanted(place) || result.frames.HasGoodFrame(place);
	};
	if (!isComplete || !hasFrame(left, left.last - 1) || !hasFrame(right, right.first))
		DecodeBetween(left, right, 1, result);
}

// Decodes the frames around the break between two stretches, from the last marker of one to the first of the other.
// margin: how many frames further out to begin and to end, if the stretches have them. Returns whether all are good.
bool MetopAhrptDecoder::DecodeBetween(const Stretch& left, const Stretch& right, size_t margin, Result& result)
{
	const size_t firstMarker = std::max(left.first, left.last - std::min(left.last, margin));
	const size_t lastMarker = std::min(right.last, right.first + margin);
	const double begin = left.PlaceOf(static_cast<double>(firstMarker));
	const double end = right.PlaceOf(static_cast<double>(lastMarker));
	const double received = (end - begin) / left.pace; // frames
	if (received < 0.05 || received > 2.2 + 2 * static_cast<double>(margin))
		return false;
	const size_t count = CountFrames(left, firstMarker, right, lastMarker);
	const double missing = std::round((static_cast<double>(count) - received) * static_cast<double>(kFrameBits));
	const size_t missingBits = static_cast<size_t>(std::max(missing, 0.0));
	const size_t receivedBits = count * kFrameBits - missingBits;
	const auto receivedFrames = static_cast<ptrdiff_t>((receivedBits + kFrameBits - 1) / kFrameBits);

	// All of these bits, once with the timing and the phase of the left side, and once with those of the right one
	std::array<std::span<int16_t>, 4> soft;
	for (size_t i = 0; i < soft.size(); ++i)
		soft[i] = _soft[i].Span().first(receivedBits + kMarkerBits);
	const auto leftMarker = static_cast<ptrdiff_t>(firstMarker);
	const auto rightMarker = static_cast<ptrdiff_t>(lastMarker);
	const ptrdiff_t leftLead = firstMarker > left.first ? 1 : 0;
	const ptrdiff_t rightLead = lastMarker < right.last ? 1 : 0;
	ReadSide(left, leftMarker - leftLead, leftMarker + receivedFrames, leftMarker, {.before = true, .after = false},
		static_cast<size_t>(leftLead) * kFrameBits, soft[0], soft[1]);
	ReadSide(right, rightMarker - receivedFrames, rightMarker + rightLead, rightMarker,
		{.before = false, .after = true}, static_cast<size_t>(receivedFrames) * kFrameBits - receivedBits, soft[2],
		soft[3]);

	_brokenFrameDecoder.Begin({soft[0], soft[1]}, {soft[2], soft[3]}, count);
	bool isComplete = true;
	for (size_t number = 0; number < count; ++number)
	{
		const bitstream::CcsdsFrameDecoder::Result decoded = _brokenFrameDecoder.Decode(number, _frame.bytes);
		// Where it begins, if it does so on this side of the break, or on the other one
		const size_t firstBit = number * kFrameBits;
		const size_t breakPlace = _brokenFrameDecoder.BreakPlace();
		const auto afterMarker = [](size_t bits) { return static_cast<double>(bits) * kBitSamples; };
		if (firstBit <= breakPlace)
			_frame.place = begin + afterMarker(firstBit);
		else
			_frame.place = begin + afterMarker(std::max(breakPlace, firstBit - std::min(firstBit, missingBits)));
		_frame.pattern = PatternOf(left, leftMarker + static_cast<ptrdiff_t>(number));
		isComplete = AddFrame(decoded, result) && isComplete;
	}
	return isComplete;
}

// firstBit: that of the first soft bit, from the period on in which the first frame begins
void MetopAhrptDecoder::ReadSide(const Stretch& stretch, ptrdiff_t firstFrame, ptrdiff_t lastFrame, ptrdiff_t marker,
	dsp::PhaseTracker::Sides sides, size_t skippedBits, std::span<int16_t> first, std::span<int16_t> second)
{
	const size_t samples = ReadSamples(stretch, firstFrame, lastFrame, _sideSamples.Span());
	const std::span<Complex> symbols =
		_sideSymbols.Span().first(samples / dsp::SymbolEqualizer::kSamplesPerSymbol);
	_equalizer.Equalize(_sideSamples.Span().first(samples), symbols);
	_phase.Measure(symbols, sides);
	_phase.TurnBack(symbols);
	const size_t firstBit = PatternOf(stretch, firstFrame);
	const size_t markerBit = firstBit + static_cast<size_t>(marker - firstFrame) * kFrameBits;
	const Complex phase =
		MarkerPhase(symbols.subspan(markerBit / kPeriodBits * kPeriodSymbols), markerBit % kPeriodBits);
	ReadSoftBits(symbols, phase, firstBit + skippedBits, first, second);
}

// How many were sent between two markers, if no more were lost than has to be. The puncturing tells it modulo 3.
size_t MetopAhrptDecoder::CountFrames(const Stretch& left, size_t firstMarker, const Stretch& right,
	size_t lastMarker)
{
	const double begin = left.PlaceOf(static_cast<double>(firstMarker));
	const double received = (right.PlaceOf(static_cast<double>(lastMarker)) - begin) / left.pace;
	constexpr double kUncertainty = 0.02;
	const size_t firstPattern = PatternOf(left, static_cast<ptrdiff_t>(firstMarker));
	const size_t lastPattern = PatternOf(right, static_cast<ptrdiff_t>(lastMarker));
	size_t count = static_cast<size_t>(std::max(std::ceil(received - kUncertainty), 1.0));
	while (MetopAhrptFrame::PatternAfter(firstPattern, count) != lastPattern)
		++count;
	return count;
}

// The best marker between two stretches, as one of its own. It wasn't clear enough to be believed without a frame that
// proves it.
std::optional<MetopAhrptDecoder::Stretch> MetopAhrptDecoder::FindMarkerBetween(const Stretch& left,
	const Stretch& right) const
{
	constexpr double kDistance = kFrameSamples / 20; // from the markers beside it
	constexpr float kLeastScore = 4;
	const double first = std::max(left.PlaceOf(static_cast<double>(left.last)) + kDistance, 1.0);
	const double last =
		std::min(right.PlaceOf(static_cast<double>(right.first)) - kDistance, static_cast<double>(kWindowSamples - 1));
	if (last - first < 2)
		return std::nullopt;
	size_t pattern = 0;
	size_t place = 0;
	float highest = kLeastScore;
	for (size_t i = 0; i < kPeriodBits; ++i)
	{
		const std::span<const float> scores = _scores.Span().subspan(i * kWindowSamples, kWindowSamples);
		for (size_t k = static_cast<size_t>(first); k < static_cast<size_t>(last); ++k)
		{
			if (scores[k] <= highest)
				continue;
			highest = scores[k];
			pattern = i;
			place = k;
		}
	}
	if (place == 0)
		return std::nullopt;
	const size_t number = left.last + 1;
	const double begin = static_cast<double>(place) + _correlator.FindOffset(_signal, pattern, place)
		+ static_cast<double>(pattern) * kBitSamples;
	return Stretch{.first = number, .last = number,
		.pattern = PatternOf({.pattern = pattern}, -static_cast<ptrdiff_t>(number)),
		.place = begin - static_cast<double>(number) * left.pace, .pace = left.pace, .score = highest};
}

// Results

bool MetopAhrptDecoder::IsWanted(double place)
{
	return place >= kMarginSamples - kFrameSamples / 2
		&& place < static_cast<double>(kWindowSamples) - kMarginSamples + kFrameSamples / 2;
}

// Finishes _frame. Returns whether it is good.
bool MetopAhrptDecoder::AddFrame(const bitstream::CcsdsFrameDecoder::Result& decoded, Result& result)
{
	_frame.isGood = decoded.isGood && _frame.bytes[bitstream::CcsdsFrameDecoder::kMarker.size()] >> 6 == kFrameVersion;
	std::copy_n(decoded.corrected.begin(), _frame.corrected.size(), _frame.corrected.begin());
	_frame.wrongBits = decoded.wrongBits;
	_frame.receivedBits = decoded.receivedBits;
	if (IsWanted(_frame.place))
		result.frames.Add(_frame);
	return _frame.isGood;
}

// Evenly spaced ones of the longest row
void MetopAhrptDecoder::CopySymbols(Result& result)
{
	std::span<const Complex> symbols = _signal;
	float level = std::numbers::sqrt2_v<float> / 2;
	if (!_rows.empty())
	{
		symbols = SymbolsOf(*std::ranges::max_element(_rows, {}, &Row::samples));
		level = _symbolLevel;
	}
	const float scale = kSymbolLevel / level;
	const auto round = [scale](float value)
	{
		constexpr float kMost = kSymbolLimit * kSymbolLevel - 1;
		return static_cast<int16_t>(std::clamp(value * scale, -kMost, kMost));
	};
	for (size_t i = 0; i < kSymbolCount; ++i)
	{
		const Complex symbol = symbols[i * symbols.size() / kSymbolCount];
		result.symbols[i] = {round(symbol.real()), round(symbol.imag())};
	}
}

} // namespace modules
