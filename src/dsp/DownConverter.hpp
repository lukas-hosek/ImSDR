// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/HalfbandDecimator.hpp"
#include "dsp/Resampler.hpp"

#include <complex>
#include <span>

namespace dsp
{

// Cuts a band out of a wider signal: moves its centre to 0 Hz and changes the sample rate
class DownConverter final
{
public:
	// In Hz. The signal stays intact up to the passband's edge on both sides of the centre, and what would be folded
	// onto it is suppressed by at least 78 dB. A passband that is too wide for one of the rates gets 90% of its span.
	DownConverter(double inputRate, double outputRate, double passband, int maxInputSamples);

	// Where the band's centre is in the input, from the middle
	void SetCenter(double hz) { _shifter.SetShift(-hz); }
	// Returns how many samples it wrote
	int Process(std::span<const std::complex<float>> input, std::complex<float>* output);

	int MaxOutputSamples() const { return _maxOutputSamples; } // for one call

private:
	// Short enough for the fast caches, however long the blocks are
	static constexpr int kPieceSamples = 4096;

	static int ChooseDecimation(double inputRate, double passband);

	int _decimation;
	int _maxOutputSamples;
	FrequencyShifter _shifter;
	HalfbandCascade _cascade;
	Resampler _resampler;
	base::AlignedBuffer<std::complex<float>> _piece{kPieceSamples};
};

} // namespace dsp
