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
using base::Ints8;
using base::Shorts16;

// In seconds, for lines that only noise disturbs. The Airspy's lines drift too fast for a longer one, and a shorter one
// takes carriers further from a line for one.
constexpr double kPatternTimeConstant = 0.3;
// Under a signal, the average of a line takes up to so many times longer. The drift does less harm there.
constexpr float kLongestPatternMemory = 30;
// The variance of a line in a window by the noise of an Airspy without gain. This and the other powers are of samples
// with a full scale of 16384.
constexpr float kQuietVariance = 0.0017f;
// The power of a line over its variance from which on it is subtracted
constexpr float kLeastLineClearness = 10;

PatternSuppressor::PatternSuppressor()
{
	// Without dither, rounding the pattern to integers leaves lines, and evenly spread numbers would make some as well
	std::mt19937 random;
	for (float& value : _dither.Span())
		value = static_cast<float>(random() / 0x1p32 - 0.5);
}

void PatternSuppressor::Reset(double sampleRate)
{
	_forgetting = static_cast<float>(kWindowPeriods * kPeriod / sampleRate / kPatternTimeConstant);
	_table.Clear();
	_place = 0;
	DropWindow();
	Restart();
}

void PatternSuppressor::Restart()
{
	_lines.Clear();
	_variances.Clear();
	std::ranges::fill(_uncertainties.Span(), 1e30f); // nothing is known
	_doubts.Clear();
	_evidence = 0;
	_distrustedCount = 0;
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
	int32_t* const sums = _sums.Data() + _place;
	const int16_t* const table = _table.Data() + _place;
	size_t i = 0;
	for (; i + Shorts16::kSize <= components.size(); i += Shorts16::kSize)
	{
		int16_t* const values = &components[i];
		(Ints8::Load(sums + i) + Ints8::Load(values)).Store(sums + i);
		(Ints8::Load(sums + i + Ints8::kSize) + Ints8::Load(values + Ints8::kSize)).Store(sums + i + Ints8::kSize);
		SubtractLimited(Shorts16::Load(values), Shorts16::Load(table + i)).Store(values);
	}
	for (; i < components.size(); ++i)
	{
		using Limits = std::numeric_limits<int16_t>;
		sums[i] += components[i];
		components[i] = static_cast<int16_t>(std::clamp<int>(components[i] - table[i], Limits::min(), Limits::max()));
	}
}

void PatternSuppressor::FinishWindow()
{
	FindLines(kWindowPeriods, _windowLines.Span());
	MeasureDisturbances();
	if (!CheckLines())
		Restart();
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
// of a line count as well.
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
	const Float8 smallest(1e-6f); // so that nothing is divided by 0 if the samples are all the same
	for (size_t i = 0; i < kPeriod; i += Float8::kSize)
	{
		Float8 sum;
		for (size_t k = 0; k < kLineCount; ++k)
			sum += Float8::Load(&_disturbances[i + k]);
		Max(sum * Float8(1.0f / kLineCount), smallest).Store(&_disturbances[i]);
	}
}

bool PatternSuppressor::CheckLines()
{
	constexpr float kLeastClearness = 30; // of lines that count for the whole pattern
	constexpr float kHighestVote = 3; // so that the few strong lines don't outvote the many weak ones
	constexpr float kLeastAdvantage = 2; // per window. Without it, chance would add up.
	constexpr float kHighestEvidence = 10;
	constexpr float kHighestDoubt = 20;
	constexpr float kMostDistrustedLines = 5;
	// More than the share of the lines that it befalls in a window
	constexpr float kDistrustByChance = 1.0f / 2000;

	Float8 sumOfVotes;
	Float8 knownCount;
	Float8 distrustedCount;
	for (size_t i = 0; i < kPeriod; i += Float8::kSize)
	{
		const Float8 line0 = Float8::Load(&_lines[i]);
		const Float8 line1 = Float8::Load(&_lines[i + Float8::kComplexSize]);
		const Float8 window0 = Float8::Load(&_windowLines[i]);
		const Float8 window1 = Float8::Load(&_windowLines[i + Float8::kComplexSize]);
		const Float8 disturbance = Float8::Load(&_disturbances[i]);
		// By how much the window gets smaller without the line
		const Float8 vote =
			(ComplexPowers(window0, window1) - ComplexPowers(window0 - line0, window1 - line1)) / disturbance;

		const Float8 power = ComplexPowers(line0, line1);
		const Float8 variance = Float8::Load(&_variances[i]);
		const Float8 limited = Max(Min(vote, Float8(kHighestVote)), Float8(-kHighestVote));
		sumOfVotes += WhereHigher(power, Float8(kLeastClearness) * variance, limited, Float8());

		const Float8 isKnown = WhereHigher(power, Float8(kLeastLineClearness) * variance, Float8(1), Float8());
		knownCount += isKnown;
		const Float8 doubt = Max(Float8::Load(&_doubts[i]) - isKnown * vote, Float8());
		const Float8 highest(kHighestDoubt);
		distrustedCount += WhereHigher(doubt, highest, Float8(1), Float8());
		WhereHigher(doubt, highest, Float8(), doubt).Store(&_doubts[i]);
		WhereHigher(doubt, highest, power, variance).Store(&_variances[i]);
		const Float8 uncertainty = Float8::Load(&_uncertainties[i]);
		WhereHigher(doubt, highest, Max(uncertainty, Float8(_forgetting) * disturbance), uncertainty)
			.Store(&_uncertainties[i]);
	}
	_evidence = std::max(_evidence - sumOfVotes.Sum() - kLeastAdvantage, 0.0f);
	// Lost samples often move the strong lines, but not the many weak ones enough
	_distrustedCount =
		std::max(_distrustedCount - kDistrustByChance * knownCount.Sum(), 0.0f) + distrustedCount.Sum();
	return _evidence <= kHighestEvidence && _distrustedCount <= kMostDistrustedLines;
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
	// -50 dBFS. The Airspy's lines are weaker, so a stronger one is a steady carrier. Only the edge of the spectrum,
	// where no signals are, can have more: there is the DC offset of its converter.
	constexpr float kHighestPower = 52 * 52;
	constexpr size_t kEdge = kPeriod / 2;

	for (size_t i = 0; i < kPeriod; i += Float8::kSize)
	{
		const Float8 line0 = Float8::Load(&_lines[i]);
		const Float8 line1 = Float8::Load(&_lines[i + Float8::kComplexSize]);
		const Float8 power = ComplexPowers(line0, line1);
		const Float8 isAllowed = WhereHigher(Float8(kHighestPower), power, Float8(1), Float8());
		const Float8 isClear =
			WhereHigher(power, Float8(kLeastLineClearness) * Float8::Load(&_variances[i]), isAllowed, Float8());
		const auto [factor0, factor1] = JoinRealImaginary(isClear, isClear);
		(line0 * factor0).Store(&_clearLines[i]);
		(line1 * factor1).Store(&_clearLines[i + Float8::kComplexSize]);
	}
	if (std::norm(_lines[kEdge]) > kLeastLineClearness * _variances[kEdge])
		_clearLines[kEdge] = _lines[kEdge];
	_fft.Inverse(_clearLines.Span());
	for (size_t i = 0; i < kPeriod; i += Float8::kComplexSize)
		(Float8::Load(&_clearLines[i]) + Float8::Load(&_dither[2 * i])).Store(&_table[2 * i]);
}

} // namespace dsp
