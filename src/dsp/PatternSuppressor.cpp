// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/PatternSuppressor.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <cassert>
#include <complex>
#include <limits>
#include <random>

namespace dsp
{

using base::Float8;
using base::Shorts16;

// In seconds, for lines that only noise disturbs. The Airspy's lines drift too fast for a longer one, and a shorter one
// takes carriers further from a line for one.
constexpr double kPatternTimeConstant = 0.3;
// Under a signal, the average of a line takes up to so many times longer. The drift does less harm there.
constexpr float kLongestPatternMemory = 30;
// The variance of a line in a window by the noise of an Airspy without gain, and the lowest that is believed. This and
// the other powers are of samples with a full scale of 16384.
constexpr float kQuietVariance = 0.0023f;
// The power of a line over its variance from which on it is subtracted
constexpr float kLeastLineClearness = 10;
// Steady carriers can be stronger than the lines of the Airspy, which are at most -61 dBFS at multiples of 1/12 of the
// rate and -71 dBFS elsewhere. These are -50 and -68.
constexpr size_t kStrongLineDistance = 512;
constexpr float kHighestStrongLinePower = 52 * 52;
constexpr float kHighestLinePower = 6.5f * 6.5f;
// How many lines may be missing from the windows before it counts as a loss of samples
constexpr float kMostMissingLines = 5;

PatternSuppressor::PatternSuppressor()
{
	// Without dither, rounding the pattern to integers leaves lines, and evenly spread numbers would make some as well
	std::mt19937 random;
	for (float& value : _dither.Span())
		value = static_cast<float>(random() / 0x1p32 - 0.5);

	std::ranges::fill(_highestPowers.Span(), kHighestLinePower);
	for (size_t i = 0; i < kPeriod; i += kStrongLineDistance)
		_highestPowers[i] = kHighestStrongLinePower;
	// No signals are at the edge of the spectrum, but the DC offset of the converter
	_highestPowers[kPeriod / 2] = std::numeric_limits<float>::infinity();
}

void PatternSuppressor::Reset(double sampleRate)
{
	_forgetting = static_cast<float>(kWindowPeriods * kPeriod / sampleRate / kPatternTimeConstant);
	_table.Clear();
	_mostMissing = kMostMissingLines;
	_place = 0;
	DropWindow();
	Restart();
}

void PatternSuppressor::Restart()
{
	_lines.Clear();
	_variances.Clear();
	_smoothedDisturbances.Clear();
	std::ranges::fill(_uncertainties.Span(), 1e30f); // nothing is known
	_doubts.Clear();
	_evidence = 0;
	_missingCount = 0;
	_missingStrongCount = 0;
}

void PatternSuppressor::DropWindow()
{
	_sums.Clear();
	_windowLength = 0;
}

void PatternSuppressor::Process(std::span<int16_t> components)
{
	assert(components.size() % 2 == 0);
	while (!components.empty())
	{
		const size_t count =
			std::min({components.size(), kLength - _place, kLength - _windowLength % kLength});
		LearnAndSubtract(components.first(count));
		components = components.subspan(count);
		_place = (_place + count) % kLength;
		_windowLength += count;
		if (_windowLength == kWindowPeriods / 2 * kLength)
			FindLines(kWindowPeriods / 2, _halfLines.Span());
		else if (_windowLength == kWindowPeriods * kLength)
			FinishWindow();
	}
}

void PatternSuppressor::Skip(uint64_t sampleCount)
{
	_place = (_place + 2 * static_cast<size_t>(sampleCount % kPeriod)) % kLength;
	DropWindow(); // every place of the pattern has to be in a window equally often
}

void PatternSuppressor::LearnAndSubtract(std::span<int16_t> components)
{
	// Each half of the window is weighted with a triangle, so that a strong carrier leaks less onto the lines beside
	// it. The weights at each place of the pattern add up to 4, so the pattern itself stays the same.
	struct Side
	{
		float start;
		float rise; // in a period
	};
	static constexpr std::array<Side, kWindowPeriods / 2> kTriangle = {{{0, 1}, {1, 1}, {2, -1}, {1, -1}}};
	const Side side = kTriangle[_windowLength / kLength % kTriangle.size()];
	const float step = side.rise / kPeriod;
	const float start = side.start + step * static_cast<float>(_windowLength % kLength / 2);
	static constexpr std::array<float, Float8::kSize> kSamples = {0, 0, 1, 1, 2, 2, 3, 3};
	Float8 weight = MultiplyAdd(Float8::Load(kSamples.data()), Float8(step), Float8(start));
	const Float8 weightStep(step * Float8::kComplexSize);

	float* const sums = _sums.Data() + _place;
	const int16_t* const table = _table.Data() + _place;
	size_t i = 0;
	for (; i + Shorts16::kSize <= components.size(); i += Shorts16::kSize)
	{
		int16_t* const values = &components[i];
		for (size_t k = i; k < i + Shorts16::kSize; k += Float8::kSize, weight += weightStep)
			MultiplyAdd(Float8::Load(&components[k]), weight, Float8::Load(sums + k)).Store(sums + k);
		SubtractLimited(Shorts16::Load(values), Shorts16::Load(table + i)).Store(values);
	}
	for (; i < components.size(); ++i)
	{
		using Limits = std::numeric_limits<int16_t>;
		sums[i] += components[i] * (start + step * static_cast<float>(i / 2));
		components[i] = static_cast<int16_t>(std::clamp<int>(components[i] - table[i], Limits::min(), Limits::max()));
	}
}

void PatternSuppressor::FinishWindow()
{
	FindLines(kWindowPeriods, _windowLines.Span());
	MeasureDisturbances();
	if (!CheckLines())
	{
		Restart();
		MeasureDisturbances(); // the loss itself looks like one
	}
	LearnLines();
	UpdateTable();
	DropWindow();
}

void PatternSuppressor::FindLines(size_t periodCount, std::span<std::complex<float>> lines)
{
	const Float8 scale(1 / static_cast<float>(periodCount * kPeriod));
	for (size_t i = 0; i < kPeriod; i += Float8::kComplexSize)
		(Float8::Load(&_sums[2 * i]) * scale).Store(&lines[i]);
	_fft.Forward(lines);
}

// Noise and signals differ between the halves of the window. A single difference depends on chance, so the neighbours
// of a line count as well. A narrow signal is on fewer lines than that, so the line's own difference counts too, but
// smoothed over a few windows.
void PatternSuppressor::MeasureDisturbances()
{
	float* const differences = &_disturbances[kNeighbours];
	for (size_t i = 0; i < kPeriod; i += Float8::kSize)
	{
		const auto difference = [&](size_t k) { return Float8::Load(&_windowLines[k]) - Float8::Load(&_halfLines[k]); };
		ComplexPowers(difference(i), difference(i + Float8::kComplexSize)).Store(differences + i);
	}
	std::copy_n(differences + kPeriod - kNeighbours, kNeighbours, differences - kNeighbours);
	std::copy_n(differences, kNeighbours, differences + kPeriod);

	// Each result is stored where the differences aren't needed any more
	constexpr size_t kLineCount = 2 * kNeighbours + 1;
	const Float8 smoothing(0.3f);
	for (size_t i = 0; i < kPeriod; i += Float8::kSize)
	{
		const Float8 difference = Float8::Load(&_disturbances[i + kNeighbours]);
		Float8 sum;
		for (size_t k = 0; k < kLineCount; ++k)
			sum += Float8::Load(&_disturbances[i + k]);
		const Float8 mean = sum * Float8(1.0f / kLineCount);
		Float8 smoothed = Float8::Load(&_smoothedDisturbances[i]);
		smoothed = MultiplyAdd(smoothing, Max(difference, mean) - smoothed, smoothed);
		smoothed.Store(&_smoothedDisturbances[i]);
		Max(Max(mean, smoothed), Float8(kQuietVariance)).Store(&_disturbances[i]);
	}
}

bool PatternSuppressor::CheckLines()
{
	constexpr float kLeastClearness = 30; // of lines that count for the whole pattern
	constexpr float kHighestVote = 3; // so that the few strong lines don't outvote the many weak ones
	constexpr float kLeastAdvantage = 2; // per window. Without it, chance would add up.
	constexpr float kHighestEvidence = 10;
	constexpr float kHighestDoubt = 20;
	constexpr float kStrongestVoteAgainst = -12; // so that it takes two windows to give up a line
	constexpr float kMostMissingStrongLines = 2;
	// What the counts of missing lines lose per window. In the count of all, chance adds a little less for each known
	// line.
	constexpr float kLeak = 0.1f;
	constexpr float kLeakPerLine = 1.0f / 2000;
	constexpr float kDecay = 0.98f; // per window, of _mostMissing

	Float8 sumOfVotes;
	Float8 knownCount;
	Float8 missingCount;
	Float8 missingStrongCount;
	for (size_t i = 0; i < kPeriod; i += Float8::kSize)
	{
		const Float8 line0 = Float8::Load(&_lines[i]);
		const Float8 line1 = Float8::Load(&_lines[i + Float8::kComplexSize]);
		const Float8 window0 = Float8::Load(&_windowLines[i]);
		const Float8 window1 = Float8::Load(&_windowLines[i + Float8::kComplexSize]);
		const Float8 power = ComplexPowers(line0, line1);
		const Float8 rest = ComplexPowers(window0 - line0, window1 - line1);
		// A line at another place leaves up to four times its power. What is far above that is a signal.
		const Float8 disturbance = Max(Float8::Load(&_disturbances[i]), rest - Float8(5) * power);
		// By how much the window gets smaller without the line
		const Float8 vote = (ComplexPowers(window0, window1) - rest) / disturbance;

		const Float8 variance = Float8::Load(&_variances[i]);
		const Float8 limited = Max(Min(vote, Float8(kHighestVote)), Float8(-kHighestVote));
		const Float8 highestPower = Float8::Load(&_highestPowers[i]);
		const Float8 isUsed = WhereHigher(highestPower, power, Float8(1), Float8());
		sumOfVotes += WhereHigher(power, Float8(kLeastClearness) * variance, isUsed * limited, Float8());

		const Float8 isKnown = WhereHigher(power, Float8(kLeastLineClearness) * variance, Float8(1), Float8());
		knownCount += isKnown;
		const Float8 before = Float8::Load(&_doubts[i]);
		const Float8 highest(kHighestDoubt);
		const Float8 isMissing = WhereHigher(before - isKnown * vote, highest, isUsed, Float8());
		missingCount += isMissing;
		missingStrongCount += WhereHigher(highestPower, Float8(kHighestLinePower), isMissing, Float8());
		const Float8 doubt = Max(before - isKnown * Max(vote, Float8(kStrongestVoteAgainst)), Float8());
		WhereHigher(doubt, highest, Float8(), doubt).Store(&_doubts[i]);
		WhereHigher(doubt, highest, power, variance).Store(&_variances[i]);
	}
	_evidence = std::max(_evidence - sumOfVotes.Sum() - kLeastAdvantage, 0.0f);
	if (_evidence > kHighestEvidence)
		return false;

	// Lost samples often move the strong lines, but not the many weak ones enough
	_missingStrongCount = std::max(_missingStrongCount - kLeak, 0.0f) + missingStrongCount.Sum();
	if (_missingStrongCount > kMostMissingStrongLines)
		return false;

	// Carriers beside other lines have the same effect, and would have it again after each restart
	_mostMissing = std::max(kDecay * _mostMissing, kMostMissingLines);
	const float leak = kLeak + kLeakPerLine * knownCount.Sum();
	_missingCount = std::max(_missingCount - leak, 0.0f) + missingCount.Sum();
	if (_missingCount <= _mostMissing)
		return true;
	_mostMissing *= 2;
	return false;
}

// The more a line is disturbed, the less the window counts for it
void PatternSuppressor::LearnLines()
{
	const Float8 one(1);
	for (size_t i = 0; i < kPeriod; i += Float8::kSize)
	{
		const Float8 disturbance = Float8::Load(&_disturbances[i]);
		const Float8 quietness = Sqrt(Float8(kQuietVariance) / disturbance);
		const Float8 speed = Min(Max(quietness, Float8(1 / kLongestPatternMemory)), one);
		const Float8 uncertainty = Float8::Load(&_uncertainties[i]);
		const Float8 share = uncertainty / ((one - Float8(_forgetting) * speed) * disturbance + uncertainty);
		(share * disturbance).Store(&_uncertainties[i]);

		const auto [share0, share1] = JoinRealImaginary(share, share);
		const Float8 line0 = Float8::Load(&_lines[i]);
		const Float8 line1 = Float8::Load(&_lines[i + Float8::kComplexSize]);
		const Float8 change0 = Float8::Load(&_windowLines[i]) - line0;
		const Float8 change1 = Float8::Load(&_windowLines[i + Float8::kComplexSize]) - line1;
		MultiplyAdd(share0, change0, line0).Store(&_lines[i]);
		MultiplyAdd(share1, change1, line1).Store(&_lines[i + Float8::kComplexSize]);

		// Signals that change only from window to window show in the change. The old value has a part in it, too, but
		// counts only as far as it is kept.
		const Float8 rest = one - share;
		const Float8 variance = Max(disturbance, rest * ComplexPowers(change0, change1));
		(rest * rest * Float8::Load(&_variances[i]) + share * share * variance).Store(&_variances[i]);
	}
}

void PatternSuppressor::UpdateTable()
{
	for (size_t i = 0; i < kPeriod; i += Float8::kSize)
	{
		const Float8 line0 = Float8::Load(&_lines[i]);
		const Float8 line1 = Float8::Load(&_lines[i + Float8::kComplexSize]);
		const Float8 power = ComplexPowers(line0, line1);
		const Float8 isAllowed = WhereHigher(Float8::Load(&_highestPowers[i]), power, Float8(1), Float8());
		const Float8 isClear =
			WhereHigher(power, Float8(kLeastLineClearness) * Float8::Load(&_variances[i]), isAllowed, Float8());
		const auto [factor0, factor1] = JoinRealImaginary(isClear, isClear);
		(line0 * factor0).Store(&_clearLines[i]);
		(line1 * factor1).Store(&_clearLines[i + Float8::kComplexSize]);
	}
	_fft.Inverse(_clearLines.Span());
	for (size_t i = 0; i < kPeriod; i += Float8::kComplexSize)
		(Float8::Load(&_clearLines[i]) + Float8::Load(&_dither[2 * i])).Store(&_table[2 * i]);
}

} // namespace dsp
