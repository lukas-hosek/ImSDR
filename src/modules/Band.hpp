// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <algorithm>

namespace modules
{

struct FrequencyRange
{
	double lowest = 0; // Hz, RF
	double highest = 0;

	double Width() const { return highest - lowest; }
};

// The part of the spectrum that a module works on. The edges are offsets from the centre: 300 and 2700 Hz for USB, and
// -2700 and -300 Hz for LSB.
struct Band
{
	double center = 0; // Hz, RF
	double lowEdge = 0;
	double highEdge = 0;

	double Lowest() const { return center + lowEdge; }
	double Highest() const { return center + highEdge; }
	double Width() const { return highEdge - lowEdge; }

	// The nearest centre to the wanted one with which the band lies inside the range. If it is too wide for that, only
	// its centre does.
	double NearestCenter(double wanted, const FrequencyRange& range) const
	{
		if (Width() > range.Width())
			return std::clamp(wanted, range.lowest, range.highest);
		return std::clamp(wanted, range.lowest - lowEdge, range.highest - highEdge);
	}
};

// One of the edges of a band as the spectrum shows it: Low is the one at the lower frequency
enum class BandEdge { Low, High };

} // namespace modules
