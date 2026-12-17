// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Converter.hpp"

namespace modules
{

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
};

// A module that can be put on a frequency. The engine keeps its band inside the SDR's span.
class ITunable
{
public:
	virtual ~ITunable() = default;

	virtual Band GetBand() const = 0;
	// With the converter that the frequency was calculated with: the module compares its own frequency with that of the
	// blocks at the tuner, because those that are still in the queue may come from before a change.
	virtual void SetCenter(double hz, const dsp::Converter& converter) = 0;
};

} // namespace modules
