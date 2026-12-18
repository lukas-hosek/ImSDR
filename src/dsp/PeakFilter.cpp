// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/PeakFilter.hpp"

#include <cmath>
#include <numbers>

namespace dsp
{

// Of each of the two filters. Together they halve the power at 50 Hz on each side.
constexpr double kPeakCutoff = 78;

PeakFilter::PeakFilter(double sampleRate)
	: _share(static_cast<float>(1 - std::exp(-2 * std::numbers::pi * kPeakCutoff / sampleRate)))
{
}

void PeakFilter::Reset()
{
	_first = 0;
	_second = 0;
}

void PeakFilter::Process(std::span<std::complex<float>> samples)
{
	for (std::complex<float>& sample : samples)
	{
		_first += _share * (sample - _first);
		_second += _share * (_first - _second);
		sample = _second;
	}
}

} // namespace dsp
