// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/NoiseBlanker.hpp"

#include "dsp/Magnitude.hpp"

#include <algorithm>
#include <cmath>

namespace dsp
{

// Times the average magnitude. The peaks of speech in SSB stay below it.
constexpr float kBlankerThreshold = 8;
// Short, so that the average follows a signal that begins, such as a CW dot, before it reaches the threshold
constexpr double kBlankerAverageSeconds = 0.005;
// Of the average, so that it can rise from silence
constexpr float kLowestAverage = 1e-7f;

NoiseBlanker::NoiseBlanker(double sampleRate)
	: _averageShare(static_cast<float>(1 - std::exp(-1 / (kBlankerAverageSeconds * sampleRate))))
{
	Reset();
}

void NoiseBlanker::Reset()
{
	_average = kLowestAverage;
	_delayed = {};
	_delayedNext = 0;
	_sinceOver = 2 * kReach + 1;
}

void NoiseBlanker::Process(std::span<std::complex<float>> samples)
{
	for (std::complex<float>& sample : samples)
	{
		const float magnitude = Magnitude(sample);
		const float threshold = kBlankerThreshold * _average;
		_sinceOver = magnitude > threshold ? 0 : std::min(_sinceOver + 1, 2 * kReach + 1);
		// A pulse counts only as far as the threshold, so that it hardly moves the average
		_average = std::max(_average + _averageShare * (std::min(magnitude, threshold) - _average), kLowestAverage);

		const std::complex<float> delayed = _delayed[_delayedNext];
		_delayed[_delayedNext] = sample;
		_delayedNext = (_delayedNext + 1) % kLatency;
		sample = _isEnabled && _sinceOver <= 2 * kReach ? 0 : delayed;
	}
}

} // namespace dsp
