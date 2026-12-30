// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/Fft.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace dsp
{

// Finds the frequency of the suppressed carrier of BPSK or QPSK. Raised to the second or the fourth power, such a
// signal has a line at so many times that frequency. So does a spur, which is why there are several candidates.
class CarrierSearch final
{
public:
	static constexpr size_t kCandidates = 3;

	// power: 2 or 4. reach: how far from 0 the carrier can be. All frequencies are parts of the sample rate, and
	// power * reach can be up to kMostReach. fftSize: of the spectra at half the rate.
	static constexpr double kMostReach = 0.215;
	CarrierSearch(int power, double reach, size_t fftSize);

	// The most likely one first. Only those that stand out clearly from the noise, so without a signal there is usually
	// none. It adds up short spectra, so it also finds a signal that is there for only a part of the time. There have to
	// be enough samples for one spectrum, 2 * fftSize + 5.
	std::span<const double> Find(std::span<const std::complex<float>> samples);

private:
	static float ScaleOf(std::span<const std::complex<float>> samples);
	void RaiseAndHalve(std::span<const std::complex<float>> samples, float scale, std::span<std::complex<float>> halved);
	void AddSpectrum();
	double OffsetOfPeak(size_t peak) const;

	int _power;
	ptrdiff_t _reach; // in lines of the spectrum, on both sides
	Fft _fft;
	std::vector<float> _window;
	// Samples of a piece at even and odd places, raised to the power
	base::AlignedBuffer<std::complex<float>, base::kPageSize> _even;
	base::AlignedBuffer<std::complex<float>, base::kPageSize> _odd;
	base::AlignedBuffer<std::complex<float>> _halved; // for one spectrum
	base::AlignedBuffer<std::complex<float>> _transform;
	base::AlignedBuffer<float> _sums; // of the powers of all lines, in the order of the transform
	std::vector<float> _powers; // of the lines from -_reach to _reach
	std::vector<float> _sorted;
	std::array<double, kCandidates> _found{};
};

} // namespace dsp
