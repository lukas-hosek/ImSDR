// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>

namespace dsp
{

// Removes a pattern that a receiver adds to its samples and that repeats exactly, as from its own clocks. In the
// spectrum, it is a set of lines at fixed places. It is learned from the samples themselves: in their average over many
// periods, signals and noise cancel out. It is subtracted from the first window on, and followed as it drifts.
//
// When samples get lost and nobody says so, the pattern is suddenly at another place. Then its strongest lines agree from
// window to window, but not with what was learned, and the learning begins afresh.
class PatternSuppressor final
{
public:
	static constexpr size_t kPeriod = 6144; // samples

	PatternSuppressor();

	// For another run: forgets the pattern. Has to be called before the first one, too.
	void Reset(double sampleRate);
	// I and Q of any number of samples
	void Process(std::span<int16_t> components);
	// Instead of Process(), for samples that are missing or that nobody needs. The pattern goes on behind them.
	void Skip(uint64_t sampleCount);

private:
	static constexpr size_t kLength = 2 * kPeriod; // of the pattern, in components
	// So many periods are averaged before the pattern is updated
	static constexpr size_t kWindowPeriods = 8;
	// The lines at multiples of 1/12 of the sample rate are checked
	static constexpr size_t kCheckedLines = 12;

	using Lines = std::array<std::complex<float>, kCheckedLines>;
	struct WindowLines
	{
		Lines average = {}; // of its periods
		std::array<float, kCheckedLines> variances = {}; // of the average, by how much the periods differ
	};

	// A period, folded to the length after which all checked lines repeat: the other lines cancel out
	template <class Value>
	using Folded = std::array<Value, 2 * kCheckedLines>;
	template <class Vector, class Value>
	static Folded<Value> Fold(const Value* period);

	void LearnAndSubtract(std::span<int16_t> components);
	void DropWindow();
	void FinishPeriod();
	void FinishWindow();
	WindowLines MeasureWindow() const;
	Lines Transform(const Folded<float>& period) const;
	bool Fits(const WindowLines& window); // whether it has the pattern that was learned
	void Update();
	void Restart();

	base::AlignedBuffer<int32_t> _sums{kLength}; // of the window
	base::AlignedBuffer<int16_t> _table{kLength}; // the pattern as it is subtracted
	base::AlignedBuffer<float> _pattern{kLength};
	base::AlignedBuffer<float> _dither{kLength};
	size_t _place = 0; // of the next component in the pattern
	size_t _windowLength = 0; // the components in _sums
	float _leastWeight = 1; // of a window in the pattern

	int64_t _learnedWindows = 0;
	std::array<Lines, kCheckedLines> _turns; // by how much a sample of a folded period counts in each line
	std::array<Folded<int32_t>, kWindowPeriods> _foldedSums = {}; // _sums after each period of the window
	WindowLines _lastWindow;
	float _misfit = 0; // smoothed over a few windows
};

} // namespace dsp
