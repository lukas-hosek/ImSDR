// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/PatternSuppressor.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <cassert>
#include <complex>
#include <limits>
#include <numbers>
#include <random>

namespace dsp
{

using base::Float8;
using base::Ints8;
using base::Shorts16;

// In seconds. The Airspy's lines drift too fast for a longer one, and with a shorter one, the notches get wider.
constexpr double kPatternTimeConstant = 0.3;

PatternSuppressor::PatternSuppressor()
{
	// Without dither, rounding the pattern to integers leaves lines, and evenly spread numbers would make some as well
	std::mt19937 random;
	for (float& value : _dither.Span())
		value = static_cast<float>(random() / 0x1p32 - 0.5);
	for (size_t i = 0; i < kCheckedLines; ++i)
		for (size_t line = 0; line < kCheckedLines; ++line)
		{
			const auto turns = static_cast<float>(line * i % kCheckedLines) / kCheckedLines;
			_turns[i][line] = std::polar(1.0f / kPeriod, -2 * std::numbers::pi_v<float> * turns);
		}
}

void PatternSuppressor::Reset(double sampleRate)
{
	_leastWeight = static_cast<float>(kWindowPeriods * kPeriod / sampleRate / kPatternTimeConstant);
	_table.Clear();
	_place = 0;
	DropWindow();
	Restart();
}

void PatternSuppressor::Restart()
{
	_pattern.Clear();
	_learnedWindows = 0;
	_misfit = 0;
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
		if (_windowLength % kLength == 0)
			FinishPeriod();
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

template <class Vector, class Value>
auto PatternSuppressor::Fold(const Value* period) -> Folded<Value>
{
	Folded<Value> folded;
	static_assert(kLength % folded.size() == 0 && folded.size() == 3 * Vector::kSize);
	Vector first, second, third; // GCC would keep an array of them in memory, which is much slower
	for (size_t i = 0; i < kLength; i += folded.size())
	{
		first += Vector::Load(period + i);
		second += Vector::Load(period + i + Vector::kSize);
		third += Vector::Load(period + i + 2 * Vector::kSize);
	}
	first.Store(folded.data());
	second.Store(folded.data() + Vector::kSize);
	third.Store(folded.data() + 2 * Vector::kSize);
	return folded;
}

void PatternSuppressor::FinishPeriod()
{
	_foldedSums[_windowLength / kLength - 1] = Fold<Ints8>(_sums.Data());
	if (_windowLength == kWindowPeriods * kLength)
		FinishWindow();
}

void PatternSuppressor::FinishWindow()
{
	const WindowLines window = MeasureWindow();
	if (_learnedWindows > 0 && !Fits(window))
		Restart();
	Update();
	_lastWindow = window;
	DropWindow();
}

// A signal can be on these lines too, and disturb the pattern there. But it is seldom on several of them, and seldom the
// same in two windows, so that beginning afresh would be of no use.
bool PatternSuppressor::Fits(const WindowLines& window)
{
	constexpr float kHighestLineMisfit = 10; // so that a single line isn't enough
	constexpr float kHighestMisfit = 14;

	const Lines pattern = Transform(Fold<Float8>(_pattern.Data()));
	float misfit = 0;
	for (size_t line = 0; line < kCheckedLines; ++line)
	{
		const float variance = window.variances[line];
		const float fromPattern = std::norm(window.average[line] - pattern[line]) / variance;
		const float fromLast = std::norm(window.average[line] - _lastWindow.average[line])
			/ (variance + _lastWindow.variances[line]);
		misfit += std::min(fromPattern, kHighestLineMisfit) - std::min(fromLast, kHighestLineMisfit);
	}
	_misfit += (misfit - _misfit) / 4;
	return _misfit <= kHighestMisfit;
}

PatternSuppressor::WindowLines PatternSuppressor::MeasureWindow() const
{
	constexpr float kSmallestVariance = 1e-6f; // so that nothing is divided by 0 if the samples are all the same

	std::array<Lines, kWindowPeriods> periods;
	WindowLines window;
	for (size_t period = 0; period < kWindowPeriods; ++period)
	{
		Folded<float> samples;
		for (size_t i = 0; i < samples.size(); ++i)
			samples[i] = static_cast<float>(_foldedSums[period][i] - (period > 0 ? _foldedSums[period - 1][i] : 0));
		periods[period] = Transform(samples);
		for (size_t line = 0; line < kCheckedLines; ++line)
			window.average[line] += periods[period][line] / static_cast<float>(kWindowPeriods);
	}
	for (size_t line = 0; line < kCheckedLines; ++line)
	{
		float sum = 0;
		for (const Lines& period : periods)
			sum += std::norm(period[line] - window.average[line]);
		window.variances[line] =
			std::max(sum / static_cast<float>(kWindowPeriods * (kWindowPeriods - 1)), kSmallestVariance);
	}
	return window;
}

PatternSuppressor::Lines PatternSuppressor::Transform(const Folded<float>& period) const
{
	constexpr size_t kVectors = kCheckedLines / Float8::kComplexSize;
	std::array<Float8, kVectors> sums;
	for (size_t i = 0; i < kCheckedLines; ++i)
		for (size_t k = 0; k < kVectors; ++k)
			sums[k] += ComplexMultiply(Float8::Repeat({period[2 * i], period[2 * i + 1]}),
				Float8::Load(&_turns[i][k * Float8::kComplexSize]));
	Lines lines;
	for (size_t k = 0; k < kVectors; ++k)
		sums[k].Store(&lines[k * Float8::kComplexSize]);
	return lines;
}

void PatternSuppressor::Update()
{
	// The first windows count equally. Later, the pattern follows the drift.
	++_learnedWindows;
	const Float8 weight(std::max(1.0f / static_cast<float>(_learnedWindows), _leastWeight));
	const Float8 scale(1.0f / kWindowPeriods);
	for (size_t i = 0; i < kLength; i += Float8::kSize)
	{
		const Float8 last = Float8::Load(&_pattern[i]);
		const Float8 next = MultiplyAdd(weight, Float8::Load(&_sums[i]) * scale - last, last);
		next.Store(&_pattern[i]);
		(next + Float8::Load(&_dither[i])).Store(&_table[i]);
	}
}

} // namespace dsp
