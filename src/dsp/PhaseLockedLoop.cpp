// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/PhaseLockedLoop.hpp"

#include <cmath>
#include <numbers>

namespace dsp
{

PhaseLockedLoop::PhaseLockedLoop(double sampleRate, double bandwidth)
{
	// The fastest response that hardly overshoots
	constexpr double kDamping = std::numbers::sqrt2 / 2;
	const double naturalFrequency = 2 * std::numbers::pi * bandwidth / sampleRate;
	_phaseGain = 2 * kDamping * naturalFrequency;
	_frequencyGain = naturalFrequency * naturalFrequency;
}

void PhaseLockedLoop::Advance(double phaseError)
{
	_frequency += _frequencyGain * phaseError;
	_phase = std::remainder(_phase + _frequency + _phaseGain * phaseError, 2 * std::numbers::pi);
}

void PhaseLockedLoop::Reset()
{
	_phase = 0;
	_frequency = 0;
}

} // namespace dsp
