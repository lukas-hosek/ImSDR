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
constexpr int kTransformsPerTurn = 25; // so that most bursts lie in a single turn
// A signal at the centre is its own mirror image, so the carrier of an AM station there would look like an imbalance
constexpr double kLeftOutHz = 10'000;
constexpr size_t kMinLeftOutBins = 8; // the skirts of the window
// The filters in front of the converter differ most at the edges
constexpr double kHighestUsedFrequency = 0.9; // as a part of half the sample rate
// The converter's rounding noise has no image, so it would say that there is no imbalance
constexpr float kMinSignalToNoise = 10;
// No receiver is as bad. What has more in common isn't an image, but for example two spurs of the same oscillator.
constexpr double kHighestImbalance = 0.1;
// A result counts as far as its square is above this many times its variance. With less, some bursts get through.
constexpr double kCaution = 8;

IqImbalanceEstimator::IqImbalanceEstimator(double sampleRate)
	: _fft(kSize), _window(MakeWindow(WindowFunction::Hann, kSize)), _samples(kSize)
{
	const size_t samplesPerTransform = static_cast<size_t>(sampleRate / kTransformsPerSecond);
	_skippedSamples = samplesPerTransform - std::min(samplesPerTransform, kSize);
	const double transformRate = sampleRate / static_cast<double>(kSize + _skippedSamples);
	_longestAverage = std::max(kShortestAverage, static_cast<int>(kAveragingSeconds * transformRate)) / kGroupCount;

	const double leftOutBins = std::ceil(kLeftOutHz / sampleRate * static_cast<double>(kSize));
	_firstBin = static_cast<size_t>(
		std::clamp(leftOutBins, static_cast<double>(kMinLeftOutBins), static_cast<double>(kSize / 8)));
	_lastBin = static_cast<size_t>(kHighestUsedFrequency * static_cast<double>(kSize / 2));
	const size_t pairCount = _lastBin - _firstBin + 1;
	_all.Resize(pairCount);
	for (Averages& group : _groups)
		group.Resize(pairCount);
	_sortedPowers.resize(2 * pairCount);
}

void IqImbalanceEstimator::Averages::Resize(size_t pairCount)
{
	upperPower.resize(pairCount);
	lowerPower.resize(pairCount);
	product.resize(pairCount);
}

void IqImbalanceEstimator::Interrupt()
{
	_sampleCount = 0;
	_samplesToSkip = 0;
}

void IqImbalanceEstimator::Restart()
{
	Interrupt();
	_transformCount = 0;
	for (Averages& group : _groups)
		group.length = 0;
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

	Averages& group = _groups[static_cast<size_t>(_transformCount / kTransformsPerTurn)];
	// The plain average at first, which then slowly forgets
	group.length = std::min(group.length + 1, _longestAverage);
	const float weight = 1.0f / static_cast<float>(group.length);
	for (size_t i = 0; i < group.product.size(); ++i)
	{
		const std::complex<float> upper = _samples[_firstBin + i];
		const std::complex<float> lower = _samples[kSize - _firstBin - i];
		group.upperPower[i] += weight * (std::norm(upper) - group.upperPower[i]);
		group.lowerPower[i] += weight * (std::norm(lower) - group.lowerPower[i]);
		// Written out, as std::complex checks for infinities on the way
		const std::complex<float> product(upper.real() * lower.real() - upper.imag() * lower.imag(),
			upper.real() * lower.imag() + upper.imag() * lower.real());
		group.product[i] += weight * (product - group.product[i]);
	}
	// Then all groups are equally long
	if (++_transformCount == kGroupCount * kTransformsPerTurn)
	{
		_transformCount = 0;
		Fit();
	}
}

void IqImbalanceEstimator::AddUpGroups()
{
	std::ranges::fill(_all.upperPower, 0.0f);
	std::ranges::fill(_all.lowerPower, 0.0f);
	std::ranges::fill(_all.product, 0.0f);
	constexpr float kWeight = 1.0f / kGroupCount;
	for (const Averages& group : _groups)
	{
		for (size_t i = 0; i < _all.product.size(); ++i)
		{
			_all.upperPower[i] += kWeight * group.upperPower[i];
			_all.lowerPower[i] += kWeight * group.lowerPower[i];
			_all.product[i] += kWeight * group.product[i];
		}
	}
}

// Most of a band is usually empty, so one of its weaker bins has only noise
float IqImbalanceEstimator::NoisePower()
{
	const auto lowerPart = std::ranges::copy(_all.upperPower, _sortedPowers.begin()).out;
	std::ranges::copy(_all.lowerPower, lowerPart);
	const auto place = _sortedPowers.begin() + static_cast<ptrdiff_t>(_sortedPowers.size() / 8);
	std::ranges::nth_element(_sortedPowers, place);
	return *place;
}

std::complex<double> IqImbalanceEstimator::TrustedMean(const GroupResults& results)
{
	std::complex<double> mean;
	for (const std::complex<double> result : results)
		mean += result / static_cast<double>(kGroupCount);
	double variance = 0; // of the mean
	for (const std::complex<double> result : results)
		variance += std::norm(result - mean) / static_cast<double>(kGroupCount * (kGroupCount - 1));
	const double square = std::norm(mean);
	return square > kCaution * variance ? mean * (1 - kCaution * variance / square) : 0;
}

// Weighted least squares. Each bin holds its own signal and the image of the other one, so for a pair at the
// frequencies u and -u: product = imbalance(-u) * upper power + imbalance(u) * lower power
void IqImbalanceEstimator::Fit()
{
	AddUpGroups();
	const float threshold = kMinSignalToNoise * NoisePower();
	// The sums of the normal equations. The products are those of each group, as each gets a result of its own.
	double offsetSquares = 0;
	double slopeSquares = 0;
	double mixed = 0;
	GroupResults offsetProducts;
	GroupResults slopeProducts;
	for (size_t i = 0; i < _all.product.size(); ++i)
	{
		const double upper = _all.upperPower[i];
		const double lower = _all.lowerPower[i];
		const double offsetPart = upper + lower;
		if (std::max(upper, lower) <= threshold || std::abs(_all.product[i]) > kHighestImbalance * offsetPart)
			continue;
		const double slopePart = (lower - upper) * static_cast<double>(_firstBin + i) / static_cast<double>(kSize / 2);
		// The product of two unrelated signals is this uncertain
		const double weight = 1 / (upper * lower);
		offsetSquares += weight * offsetPart * offsetPart;
		slopeSquares += weight * slopePart * slopePart;
		mixed += weight * offsetPart * slopePart;
		for (size_t group = 0; group < kGroupCount; ++group)
		{
			const std::complex<double> product(_groups[group].product[i]);
			offsetProducts[group] += weight * offsetPart * product;
			slopeProducts[group] += weight * slopePart * product;
		}
	}
	if (offsetSquares == 0)
		return;

	// The imbalance where the signals are and the slope have independent errors, unlike the offset and the slope. A
	// single station says much about the first and little about the second.
	const double signalPlace = mixed / offsetSquares;
	const double remainingSquares = slopeSquares - signalPlace * mixed;
	// Otherwise there is only a rounding error left, as all signals are at the same place
	const bool hasSlope = remainingSquares > 1e-9 * slopeSquares;
	GroupResults imbalances;
	GroupResults slopes;
	for (size_t group = 0; group < kGroupCount; ++group)
	{
		imbalances[group] = offsetProducts[group] / offsetSquares;
		if (hasSlope)
			slopes[group] = (slopeProducts[group] - signalPlace * offsetProducts[group]) / remainingSquares;
	}
	const std::complex<double> slope = TrustedMean(slopes);
	const IqImbalance result{.offset = TrustedMean(imbalances) - signalPlace * slope, .slope = slope};
	// Also false for what isn't a number
	if (std::abs(result.offset) + std::abs(result.slope) <= kHighestImbalance)
		_result = result;
}

} // namespace dsp
