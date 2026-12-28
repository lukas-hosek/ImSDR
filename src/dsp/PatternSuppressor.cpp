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
}

void PatternSuppressor::Reset(double sampleRate)
{
	_leastWeight = static_cast<float>(kWindowPeriods * kPeriod / sampleRate / kPatternTimeConstant);
	_table.Clear();
	_sums.Clear();
	_place = 0;
	_windowLength = 0;
	Restart();
}

// The table stays until there is a new one: if nothing was lost after all, it is still right
void PatternSuppressor::Restart()
{
	_pattern.Clear();
	_learnedWindows = 0;
	_variances = {};
	_misfit = kCheckedLines; // what it is on average while the pattern fits
}

void PatternSuppressor::Process(std::span<int16_t> components)
{
	assert(components.size() % 2 == 0);
	while (!components.empty())
	{
		const size_t count =
			std::min({components.size(), kLength - _place, kWindowPeriods * kLength - _windowLength});
		LearnAndSubtract(components.first(count));
		components = components.subspan(count);
		_place = (_place + count) % kLength;
		_windowLength += count;
		if (_windowLength == kWindowPeriods * kLength)
			FinishWindow();
	}
}

void PatternSuppressor::Skip(uint64_t sampleCount)
{
	_place = (_place + 2 * static_cast<size_t>(sampleCount % kPeriod)) % kLength;
	// Every place of the pattern has to be in a window equally often
	_sums.Clear();
	_windowLength = 0;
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
	if (_learnedWindows == 0 || Fits())
		Update();
	else
		Restart(); // not with this window, as the gap may be inside it
	_sums.Clear();
	_windowLength = 0;
}

bool PatternSuppressor::Fits()
{
	constexpr int kCheckedAfter = 8; // windows. Before, it isn't known what is usual.
	constexpr float kHighestMisfit = 25;
	constexpr float kSmallestVariance = 1e-6f; // so that nothing is divided by 0 if the samples are all the same

	std::array<float, kCheckedLines> errors = MeasureErrors();
	if (_learnedWindows > kCheckedAfter)
	{
		float misfit = 0;
		for (size_t line = 0; line < kCheckedLines; ++line)
		{
			misfit += errors[line] / _variances[line];
			errors[line] = std::min(errors[line], 10 * _variances[line]); // one bad window shouldn't hide the next one
		}
		_misfit += (misfit - _misfit) / 4;
		if (_misfit > kHighestMisfit)
			return false;
	}
	const float weight = std::max(1.0f / static_cast<float>(_learnedWindows), 0.05f);
	for (size_t line = 0; line < kCheckedLines; ++line)
		_variances[line] += weight * (std::max(errors[line], kSmallestVariance) - _variances[line]);
	return true;
}

// The power of the lines in what the window has and the pattern hasn't
std::array<float, PatternSuppressor::kCheckedLines> PatternSuppressor::MeasureErrors() const
{
	// These lines repeat after so few samples that all the others cancel out when the pattern is folded to this length
	constexpr size_t kVectors = 2 * kCheckedLines / Float8::kSize;
	static_assert(kLength % (2 * kCheckedLines) == 0 && 2 * kCheckedLines % Float8::kSize == 0);
	const Float8 scale(1.0f / kWindowPeriods);
	std::array<Float8, kVectors> folded;
	for (size_t i = 0; i < kLength; i += 2 * kCheckedLines)
		for (size_t k = 0; k < kVectors; ++k)
		{
			const size_t place = i + k * Float8::kSize;
			folded[k] += Float8::Load(&_sums[place]) * scale - Float8::Load(&_pattern[place]);
		}
	std::array<std::complex<float>, kCheckedLines> samples;
	for (size_t k = 0; k < kVectors; ++k)
		folded[k].Store(samples.data() + k * Float8::kComplexSize);

	std::array<float, kCheckedLines> errors;
	for (size_t line = 0; line < kCheckedLines; ++line)
	{
		std::complex<float> sum;
		for (size_t i = 0; i < kCheckedLines; ++i)
		{
			const auto turns = static_cast<float>(line * i % kCheckedLines) / kCheckedLines;
			sum += samples[i] * std::polar(1.0f, -2 * std::numbers::pi_v<float> * turns);
		}
		errors[line] = std::norm(sum / static_cast<float>(kPeriod));
	}
	return errors;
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
