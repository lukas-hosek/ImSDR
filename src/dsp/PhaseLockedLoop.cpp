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
	// Written out, as std::remainder takes longer than everything else here
	constexpr double kWholeTurn = 2 * std::numbers::pi;
	const double phase = _phase + _frequency + _phaseGain * phaseError;
	_phase = phase - kWholeTurn * std::nearbyint(phase / kWholeTurn);
}

void PhaseLockedLoop::Reset()
{
	_phase = 0;
	_frequency = 0;
}

} // namespace dsp
