// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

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
	BandFilter(double sampleRate, double transition, int maxInputSamples);

	// In Hz, also negative. Each edge is in the middle of its transition, where the signal is halved.
	void SetEdges(double low, double high);
	void Process(std::span<std::complex<float>> samples);
	void Reset(); // as if there had been silence before

private:
	double _sampleRate;
	double _low = 0;
	double _high = 0;
	base::AlignedBuffer<float> _window;
	// Of the filter: the real and the imaginary parts
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	base::AlignedBuffer<std::complex<float>> _samples; // starts with those from the call before
};

} // namespace dsp
