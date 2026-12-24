// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/SpectralFilter.hpp"

#include "dsp/Window.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace dsp
{

// A tone has to stay this far above the bins a little further away, through the whole window. A voice's harmonics
// move or pause within it, down to the noise.
constexpr float kNotchThreshold = 31.6f; // 15 dB
constexpr double kNotchWindowPartSeconds = 0.1;
constexpr size_t kNotchWindowParts = 4;
// The bins compared with: beyond the skirts of the window around a tone
constexpr size_t kNotchNear = 4;
constexpr size_t kNotchFar = 6;
constexpr size_t kNotchHalfWidth = 2; // bins on each side of a tone that it takes away
constexpr float kNotchPowerShare = 0.5f;
constexpr float kNotchGainShare = 0.3f;
// Follows noise that gets stronger within this window, and speech keeps it no longer than its words
constexpr double kNoiseWindowPartSeconds = 0.25;
constexpr size_t kNoiseWindowParts = 6;
constexpr float kSmoothingShare = 0.3f;
// The minimum of the smoothed power of noise over that window is this far below its average, 5 dB
constexpr float kNoiseBias = 3.2f;
// Of the signal to noise ratio before, which keeps the gains from jumping in noise and making it warble
constexpr float kPriorWeight = 0.98f;
// Of the noise, also after silence, so that the ratio of the power to it stays far from the largest float
constexpr float kTinyNoise = 1e-20f;

static size_t PiecesIn(double seconds, double pieceRate)
{
	return static_cast<size_t>(std::max(1.0, std::round(seconds * pieceRate)));
}

SpectralFilter::SpectralFilter(double sampleRate)
	: _fft(kSize), _window(MakeWindow(WindowFunction::Hann, kSize)), _input(kSize), _output(kHop), _tail(kHop),
	  _spectrum(kSize), _power(kSize), _notchPower(kSize),
	  _notchMinimum(kSize, PiecesIn(kNotchWindowPartSeconds, sampleRate / kHop), kNotchWindowParts),
	  _notchTarget(kSize), _notchGain(kSize), _smoothedPower(kSize),
	  _noiseMinimum(kSize, PiecesIn(kNoiseWindowPartSeconds, sampleRate / kHop), kNoiseWindowParts),
	  _reductionGain(kSize), _lastSignalToNoise(kSize)
{
	for (float& value : _window)
		value = std::sqrt(value);
	Reset();
}

void SpectralFilter::SetNoiseReduction(std::optional<NoiseReductionStrength> strength)
{
	if (!strength)
		_hasReductionState = false;
	_reduction = strength;
}

void SpectralFilter::Reset()
{
	std::ranges::fill(_input, 0.0f);
	std::ranges::fill(_output, 0.0f);
	std::ranges::fill(_tail, 0.0f);
	std::ranges::fill(_notchGain, 1.0f);
	_notchMinimum.Reset();
	_noiseMinimum.Reset();
	_position = 0;
	_isFirstPiece = true;
	_hasReductionState = false;
}

void SpectralFilter::Process(std::span<std::complex<float>> samples)
{
	while (!samples.empty())
	{
		const size_t count = std::min(samples.size(), kHop - _position);
		std::copy_n(samples.data(), count, &_input[kHop + _position]);
		std::copy_n(&_output[_position], count, samples.data());
		samples = samples.subspan(count);
		_position += count;
		if (_position == kHop)
		{
			ProcessPiece();
			_position = 0;
		}
	}
}

void SpectralFilter::ProcessPiece()
{
	for (size_t k = 0; k < kSize; ++k)
		_spectrum[k] = _input[k] * _window[k];
	_fft.Forward(_spectrum);
	std::ranges::transform(_spectrum, _power.begin(), [](std::complex<float> value) { return std::norm(value); });
	if (_isFirstPiece)
	{
		_notchPower = _power;
		_smoothedPower = _power;
		_isFirstPiece = false;
	}
	// Both follow the signal also while they are off, so that they work at once when they are turned on
	UpdateNotch();
	UpdateNoiseReduction();
	for (size_t k = 0; k < kSize; ++k)
	{
		const float notch = _isNotchOn ? _notchGain[k] : 1;
		const float reduction = _reduction ? _reductionGain[k] : 1;
		_spectrum[k] *= notch * reduction / kSize; // together, the transforms multiply by their size
	}
	_fft.Inverse(_spectrum);

	// The halves of overlapping pieces add up to the signal
	for (size_t i = 0; i < kHop; ++i)
	{
		_output[i] = _tail[i] + _spectrum[i] * _window[i];
		_tail[i] = _spectrum[kHop + i] * _window[kHop + i];
	}
	std::copy(_input.begin() + kHop, _input.end(), _input.begin());
}

void SpectralFilter::UpdateNotch()
{
	for (size_t k = 0; k < kSize; ++k)
		_notchPower[k] += kNotchPowerShare * (_power[k] - _notchPower[k]);
	_notchMinimum.Update(_notchPower);
	const std::span<const float> minima = _notchMinimum.Minimum();
	// The spectrum is a circle: with some bins of the other end at each end, no index has to wrap around
	std::array<float, kSize + 2 * kNotchFar> circle;
	std::ranges::copy(minima.last(kNotchFar), circle.begin());
	std::ranges::copy(minima, circle.begin() + kNotchFar);
	std::ranges::copy(minima.first(kNotchFar), circle.end() - kNotchFar);
	std::ranges::fill(_notchTarget, 1.0f);
	for (size_t k = 0; k < kSize; ++k)
	{
		const float* here = &circle[kNotchFar + k];
		const float around = (*(here - kNotchNear) + here[kNotchNear] + *(here - kNotchFar) + here[kNotchFar]) / 4;
		const bool isPeak = *here > kNotchThreshold * around && *here >= *(here - 1) && *here >= here[1];
		if (!isPeak)
			continue;
		for (size_t offset = 0; offset <= 2 * kNotchHalfWidth; ++offset)
			_notchTarget[(k + kSize - kNotchHalfWidth + offset) % kSize] = 0;
	}
	for (size_t k = 0; k < kSize; ++k)
		_notchGain[k] += kNotchGainShare * (_notchTarget[k] - _notchGain[k]);
}

// A Wiener filter, with the signal to noise ratio from the gain of the piece before ("decision directed")
void SpectralFilter::UpdateNoiseReduction()
{
	for (size_t k = 0; k < kSize; ++k)
		_smoothedPower[k] += kSmoothingShare * (_power[k] - _smoothedPower[k]);
	_noiseMinimum.Update(_smoothedPower);
	if (!_reduction)
		return;
	const std::span<const float> noise = _noiseMinimum.Minimum();
	const float floor = std::pow(10.0f, _reduction->floorDb / 20);
	const float noiseScale = _reduction->overSubtraction * kNoiseBias;
	for (size_t k = 0; k < kSize; ++k)
	{
		const float signalToNoise = _power[k] / std::max(noiseScale * noise[k], kTinyNoise);
		if (!_hasReductionState)
		{
			_reductionGain[k] = 1;
			_lastSignalToNoise[k] = signalToNoise;
		}
		const float prior = kPriorWeight * _reductionGain[k] * _reductionGain[k] * _lastSignalToNoise[k]
			+ (1 - kPriorWeight) * std::max(signalToNoise - 1, 0.0f);
		_reductionGain[k] = std::max(prior / (1 + prior), floor);
		_lastSignalToNoise[k] = signalToNoise;
	}
	_hasReductionState = true;
}

} // namespace dsp
