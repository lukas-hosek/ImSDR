// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Fft.hpp"

#include <complex>
#include <span>
#include <vector>

namespace dsp
{

// How strong the mirror image of a signal is, and at which phase: offset + slope * u, where u is the image's frequency
// as a part of half the sample rate. The offset comes from a difference in gain between I and Q, or from a phase that
// isn't 90 degrees, and the slope from a difference in delay.
struct IqImbalance
{
	std::complex<double> offset;
	std::complex<double> slope;
};

// Finds the imbalance of a receiver from the signals that it receives, without knowing anything about them. Two
// signals on both sides of the centre have nothing in common, so what they do have in common is an image.
// It looks at a part of the samples only, and doesn't allocate after the constructor.
class IqImbalanceEstimator final
{
public:
	explicit IqImbalanceEstimator(double sampleRate);

	void Add(std::span<const std::complex<float>> samples);
	// Zero until there is a first result. Without signals, it stays as it is.
	const IqImbalance& Result() const { return _result; }

	void Restart(); // for other signals. The last result stays until there is a new one.
	void Reset(); // as if new

private:
	static constexpr size_t kSize = 2048; // of a transform

	void AddTransform();
	void Fit();
	float NoisePower();

	Fft _fft;
	std::vector<float> _window;
	size_t _skippedSamples; // between two transforms
	int _longestAverage; // in transforms
	size_t _firstBin; // those closer to the centre and to the edges are left out
	size_t _lastBin;

	std::vector<std::complex<float>> _samples; // for the next transform
	size_t _sampleCount = 0;
	size_t _samplesToSkip = 0;

	// Averages, for each pair of bins at the same distance from the centre
	std::vector<float> _upperPower;
	std::vector<float> _lowerPower;
	std::vector<std::complex<float>> _product; // of the two bins
	std::vector<float> _sortedPowers;
	int _averageLength = 0;
	int _transformsUntilFit;
	IqImbalance _result;
};

} // namespace dsp
