// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Fft.hpp"
#include "dsp/SlidingMinimum.hpp"

#include <complex>
#include <optional>
#include <span>
#include <vector>

namespace dsp
{

// How strongly a noise reduction works
struct NoiseReductionStrength
{
	float overSubtraction = 1; // times the noise that it measures, which it takes away
	float floorDb = -12; // the most that it weakens any part of the spectrum
};

// Changes the spectrum of audio, or of a channel, in short overlapping pieces. The automatic notch takes away steady
// tones, such as the whistle of a carrier nearby. The noise reduction weakens the parts of the spectrum that hold
// mostly noise. The output is late by kLatency samples, also while both are off, so that turning one on or off makes
// no jump.
class SpectralFilter final
{
public:
	static constexpr size_t kSize = 1024; // of each piece: 21 ms at 48 kHz
	static constexpr size_t kLatency = kSize;

	explicit SpectralFilter(double sampleRate);

	void SetNotch(bool isOn) { _isNotchOn = isOn; }
	void SetNoiseReduction(std::optional<NoiseReductionStrength> strength);
	// In place
	void Process(std::span<std::complex<float>> samples);
	void Reset(); // for another signal

private:
	// The pieces overlap by half
	static constexpr size_t kHop = kSize / 2;

	void ProcessPiece();
	void UpdateNotch();
	void UpdateNoiseReduction();

	Fft _fft;
	std::vector<float> _window; // the square root of Hann's, once before and once after the transform
	bool _isNotchOn = false;
	std::optional<NoiseReductionStrength> _reduction;

	std::vector<std::complex<float>> _input; // the piece before and the current one
	size_t _position = 0; // in the current piece
	std::vector<std::complex<float>> _output; // to give out during the current piece
	std::vector<std::complex<float>> _tail; // of the last piece, to add to the next one
	std::vector<std::complex<float>> _spectrum;
	std::vector<float> _power;
	bool _isFirstPiece = true;

	// For each bin. The notch finds the bins whose minimum stays far above that of the bins around them.
	std::vector<float> _notchPower; // smoothed a little
	SlidingMinimum _notchMinimum;
	std::vector<float> _notchTarget;
	std::vector<float> _notchGain; // moves towards the target, so that it doesn't click
	// The noise is the minimum of the smoothed power over a window longer than the words of speech
	std::vector<float> _smoothedPower;
	SlidingMinimum _noiseMinimum;
	bool _hasReductionState = false;
	std::vector<float> _reductionGain; // of the last piece
	std::vector<float> _lastSignalToNoise; // power to noise, of the last piece
};

} // namespace dsp
