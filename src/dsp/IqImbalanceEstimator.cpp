// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/IqImbalanceEstimator.hpp"

#include "dsp/Window.hpp"

#include <algorithm>
#include <cmath>

namespace dsp
{

// More than these would hardly make the result better
constexpr double kTransformsPerSecond = 1000;
constexpr double kAveragingSeconds = 5;
constexpr int kShortestAverage = 1000; // at low sample rates, where there are fewer transforms
constexpr int kTransformsBeforeFirstFit = 300;
constexpr int kTransformsPerFit = 100;
// A signal at the centre is its own mirror image, so the carrier of an AM station there would look like an imbalance
constexpr double kLeftOutHz = 10'000;
constexpr size_t kMinLeftOutBins = 8; // the skirts of the window
// The filters in front of the converter differ most at the edges
constexpr double kHighestUsedFrequency = 0.9; // as a part of half the sample rate
// The converter's rounding noise has no image, so it would say that there is no imbalance
constexpr float kMinSignalToNoise = 10;
// What is likely before anything was received. It matters where the signals say little: two stations that mirror each
// other can't tell offset and slope apart. Receivers differ less in delay than in gain.
constexpr double kExpectedOffset = 0.02;
constexpr double kExpectedSlope = 0.005;
constexpr double kHighestImbalance = 0.1; // no receiver is as bad, so a higher result is wrong

IqImbalanceEstimator::IqImbalanceEstimator(double sampleRate)
	: _fft(kSize), _window(MakeWindow(WindowFunction::Hann, kSize)), _samples(kSize),
	  _transformsUntilFit(kTransformsBeforeFirstFit)
{
	const size_t samplesPerTransform = static_cast<size_t>(sampleRate / kTransformsPerSecond);
	_skippedSamples = samplesPerTransform - std::min(samplesPerTransform, kSize);
	const double transformRate = sampleRate / static_cast<double>(kSize + _skippedSamples);
	_longestAverage = std::max(kShortestAverage, static_cast<int>(kAveragingSeconds * transformRate));

	const double leftOutBins = std::ceil(kLeftOutHz / sampleRate * static_cast<double>(kSize));
	_firstBin = static_cast<size_t>(
		std::clamp(leftOutBins, static_cast<double>(kMinLeftOutBins), static_cast<double>(kSize / 8)));
	_lastBin = static_cast<size_t>(kHighestUsedFrequency * static_cast<double>(kSize / 2));
	const size_t pairCount = _lastBin - _firstBin + 1;
	_upperPower.resize(pairCount);
	_lowerPower.resize(pairCount);
	_product.resize(pairCount);
	_sortedPowers.resize(2 * pairCount);
}

void IqImbalanceEstimator::Restart()
{
	_sampleCount = 0;
	_samplesToSkip = 0;
	_averageLength = 0;
	_transformsUntilFit = kTransformsBeforeFirstFit;
}

void IqImbalanceEstimator::Reset()
{
	Restart();
	_result = {};
}

void IqImbalanceEstimator::Add(std::span<const std::complex<float>> samples)
{
	while (!samples.empty())
	{
		size_t count;
		if (_samplesToSkip > 0)
		{
			count = std::min(_samplesToSkip, samples.size());
			_samplesToSkip -= count;
		}
		else
		{
			count = std::min(kSize - _sampleCount, samples.size());
			std::ranges::copy(samples.first(count), &_samples[_sampleCount]);
			_sampleCount += count;
			if (_sampleCount == kSize)
			{
				AddTransform();
				_sampleCount = 0;
				_samplesToSkip = _skippedSamples;
			}
		}
		samples = samples.subspan(count);
	}
}

void IqImbalanceEstimator::AddTransform()
{
	for (size_t i = 0; i < kSize; ++i)
		_samples[i] *= _window[i];
	_fft.Forward(_samples);

	// The plain average at first, which then slowly forgets
	_averageLength = std::min(_averageLength + 1, _longestAverage);
	const float weight = 1.0f / static_cast<float>(_averageLength);
	const size_t pairCount = _product.size();
	for (size_t i = 0; i < pairCount; ++i)
	{
		const std::complex<float> upper = _samples[_firstBin + i];
		const std::complex<float> lower = _samples[kSize - _firstBin - i];
		_upperPower[i] += weight * (std::norm(upper) - _upperPower[i]);
		_lowerPower[i] += weight * (std::norm(lower) - _lowerPower[i]);
		// Written out, as std::complex checks for infinities on the way
		const std::complex<float> product(upper.real() * lower.real() - upper.imag() * lower.imag(),
			upper.real() * lower.imag() + upper.imag() * lower.real());
		_product[i] += weight * (product - _product[i]);
	}
	if (--_transformsUntilFit == 0)
	{
		_transformsUntilFit = kTransformsPerFit;
		Fit();
	}
}

// Most of a band is usually empty, so one of its weaker bins has only noise
float IqImbalanceEstimator::NoisePower()
{
	const auto lowerPart = std::ranges::copy(_upperPower, _sortedPowers.begin()).out;
	std::ranges::copy(_lowerPower, lowerPart);
	const auto place = _sortedPowers.begin() + static_cast<ptrdiff_t>(_sortedPowers.size() / 8);
	std::ranges::nth_element(_sortedPowers, place);
	return *place;
}

// Weighted least squares. Each bin holds its own signal and the image of the other one, so for a pair at the
// frequencies u and -u: product = imbalance(-u) * upper power + imbalance(u) * lower power
void IqImbalanceEstimator::Fit()
{
	const float threshold = kMinSignalToNoise * NoisePower();
	// The sums of the normal equations, starting with what is expected
	double offsetSquares = 1 / (_averageLength * kExpectedOffset * kExpectedOffset);
	double slopeSquares = 1 / (_averageLength * kExpectedSlope * kExpectedSlope);
	double mixed = 0;
	std::complex<double> offsetProducts;
	std::complex<double> slopeProducts;
	bool hasSignal = false;
	for (size_t i = 0; i < _product.size(); ++i)
	{
		if (std::max(_upperPower[i], _lowerPower[i]) <= threshold)
			continue;
		hasSignal = true;
		const double upper = _upperPower[i];
		const double lower = _lowerPower[i];
		const double offsetPart = upper + lower;
		const double slopePart = (lower - upper) * static_cast<double>(_firstBin + i) / static_cast<double>(kSize / 2);
		// The product of two unrelated signals is this uncertain
		const double weight = 1 / (upper * lower);
		offsetSquares += weight * offsetPart * offsetPart;
		slopeSquares += weight * slopePart * slopePart;
		mixed += weight * offsetPart * slopePart;
		const std::complex<double> product(_product[i]);
		offsetProducts += weight * offsetPart * product;
		slopeProducts += weight * slopePart * product;
	}
	if (!hasSignal)
		return;
	const double determinant = offsetSquares * slopeSquares - mixed * mixed;
	const IqImbalance result = {
		.offset = (slopeSquares * offsetProducts - mixed * slopeProducts) / determinant,
		.slope = (offsetSquares * slopeProducts - mixed * offsetProducts) / determinant,
	};
	// Also false for what isn't a number
	if (std::abs(result.offset) + std::abs(result.slope) <= kHighestImbalance)
		_result = result;
}

} // namespace dsp
