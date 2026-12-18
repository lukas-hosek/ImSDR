// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <complex>
#include <span>

namespace dsp
{

// Silences short pulses far stronger than the signal, such as those of a car's ignition or an electric fence. It works
// on a channel wider than the signal, where the pulses are still short, before a filter spreads them out. The output
// is late by kLatency samples, so that the start of a pulse is silenced too.
class NoiseBlanker final
{
public:
	static constexpr size_t kReach = 4; // samples silenced before and after each one over the threshold
	static constexpr size_t kLatency = kReach;

	explicit NoiseBlanker(double sampleRate);

	// Off, it only delays, and keeps following the signal, so that turning it on makes no jump
	void SetEnabled(bool isEnabled) { _isEnabled = isEnabled; }
	// In place
	void Process(std::span<std::complex<float>> samples);
	void Reset(); // for another signal

private:
	bool _isEnabled = true;
	float _averageShare;
	float _average; // magnitude, of the samples that aren't silenced
	std::array<std::complex<float>, kLatency> _delayed = {};
	size_t _delayedNext = 0; // in _delayed: the oldest
	size_t _sinceOver; // samples since the last one over the threshold
};

} // namespace dsp
