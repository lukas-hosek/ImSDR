// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/Resampler.hpp"

#include <array>
#include <complex>
#include <optional>
#include <span>

namespace dsp
{

// The tones of CTCSS in Hz, which two-way radios send below the voice, so that a receiver opens only for its own group
constexpr std::array<double, 51> kCtcssTones = {67.0, 69.3, 71.9, 74.4, 77.0, 79.7, 82.5, 85.4, 88.5, 91.5, 94.8,
	97.4, 100.0, 103.5, 107.2, 110.9, 114.8, 118.8, 123.0, 127.3, 131.8, 136.5, 141.3, 146.2, 150.0, 151.4, 156.7,
	159.8, 162.2, 165.5, 167.9, 171.3, 173.8, 177.3, 179.9, 183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5, 206.5,
	210.7, 218.1, 225.7, 229.1, 233.6, 241.8, 250.3, 254.1};

// Opens while the demodulated signal of an FM channel carries one of the CTCSS tones, stronger than any other one.
// Without a tone, it is always open.
class ToneSquelch final
{
public:
	ToneSquelch(double sampleRate, int maxInputSamples);

	// One of kCtcssTones, or none
	void SetTone(std::optional<size_t> index);
	// Of the FM demodulator, before any filter: 1 is the full deviation
	void Process(std::span<const float> demodulated);
	bool IsOpen() const { return _isOpen; }
	void Reset(); // for another signal

private:
	// Enough for the highest tone
	static constexpr double kRate = 1'200;

	// Rounded up to whole vectors. Behind the last tone, everything is 0.
	static constexpr size_t kPlaces =
		(kCtcssTones.size() + base::Float8::kSize - 1) / base::Float8::kSize * base::Float8::kSize;

	struct Bank
	{
		alignas(32) std::array<float, kPlaces> real = {};
		alignas(32) std::array<float, kPlaces> imaginary = {};
	};

	void ProcessSlowSample(float sample);

	std::optional<size_t> _tone;
	Resampler _toSlowRate;
	base::AlignedBuffer<std::complex<float>> _input;
	base::AlignedBuffer<std::complex<float>> _slow;
	float _share;
	// For each tone: its oscillator, how far that turns for each sample, and two one-pole filters of what it gives
	Bank _oscillators;
	Bank _rotations;
	Bank _first;
	Bank _second;
	bool _isOpen = true;
};

} // namespace dsp
