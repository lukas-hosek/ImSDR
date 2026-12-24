// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/FirFilter.hpp"

#include <complex>
#include <span>

namespace dsp
{

// Keeps what lies between two frequencies, which can be moved while the filter runs
class BandFilter final
{
public:
	// transition: the distance in Hz from where the filter keeps everything to where it suppresses at least 80 dB.
	// The shorter it is, the longer the filter takes.
	BandFilter(double sampleRate, double transition);

	// In Hz, also negative. Each edge is in the middle of its transition, where the signal is halved.
	void SetEdges(double low, double high);
	void Process(std::span<std::complex<float>> samples) { _filter.Process(samples); }
	void Reset() { _filter.Reset(); } // as if there had been silence before

private:
	double _sampleRate;
	double _low = 0;
	double _high = 0;
	base::AlignedBuffer<float> _window;
	base::AlignedBuffer<std::complex<float>> _coefficients;
	FirFilter _filter;
};

} // namespace dsp
