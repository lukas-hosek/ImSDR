// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/Fft.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>

namespace dsp
{

// Removes a pattern that a receiver adds to its samples and that repeats exactly, as from its own clocks. In the
// spectrum, it is a set of lines at fixed places. They are learned from the samples themselves: in their average over
// many periods, signals and noise cancel out. What is left of these on a line shows in how much it changes, and only
// lines that are clearly there are subtracted. So signals stay as they are, also when the receiver is tuned and they
// move. The first window is enough to begin with, and later ones follow the pattern as it drifts.
//
// When samples get lost and nobody says so, the pattern is suddenly at another place. Then its lines don't fit any
// more, and the learning begins afresh.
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
	static constexpr size_t kNeighbours = 2; // of a line on each side, that tell how much it is disturbed

	void LearnAndSubtract(std::span<int16_t> components);
	void DropWindow();
	void FinishWindow();
	void Restart();
	// The lines of the first periods of the window
	void FindLines(size_t periodCount, std::span<std::complex<float>> lines);
	void MeasureDisturbances();
	// Whether the pattern is still in the window. A single line that isn't is no longer trusted: it was a signal.
	bool CheckLines();
	void LearnLines();
	void UpdateTable();

	base::AlignedBuffer<float> _sums{kLength}; // of the window, with weights
	base::AlignedBuffer<int16_t> _table{kLength}; // the pattern as it is subtracted
	base::AlignedBuffer<float> _dither{kLength};
	size_t _place = 0; // of the next component in the pattern
	size_t _windowLength = 0; // the components in _sums

	Fft _fft{kPeriod};
	base::AlignedBuffer<std::complex<float>> _halfLines{kPeriod}; // of the first half of the window
	base::AlignedBuffer<std::complex<float>> _windowLines{kPeriod};
	base::AlignedBuffer<float> _disturbances{kPeriod + 2 * kNeighbours}; // the variances of _windowLines
	base::AlignedBuffer<float> _smoothedDisturbances{kPeriod};
	base::AlignedBuffer<std::complex<float>> _lines{kPeriod}; // of the pattern
	base::AlignedBuffer<float> _variances{kPeriod}; // of _lines
	base::AlignedBuffer<float> _uncertainties{kPeriod}; // the higher, the more the next window counts for a line
	base::AlignedBuffer<float> _doubts{kPeriod}; // whether a line is still there
	base::AlignedBuffer<float> _highestPowers{kPeriod}; // that a line of the pattern can have
	base::AlignedBuffer<std::complex<float>> _clearLines{kPeriod};
	float _forgetting = 1; // the share of a window in a line that only noise disturbs
	float _evidence = 0; // against the whole pattern
	float _missingCount = 0; // known lines that weren't in the windows, recently
	float _missingStrongCount = 0;
	float _mostMissing = 0; // for _missingCount, before the learning begins afresh
};

} // namespace dsp
