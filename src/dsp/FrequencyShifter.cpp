// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/FrequencyShifter.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr size_t kComplexPerVector = base::Float8::kSize / 2;
constexpr double kWholeTurn = 0x1p64;

static uint64_t ToPhase(double turns)
{
	const double fraction = turns - std::floor(turns);
	// A tiny negative number is rounded to a whole turn
	return fraction < 1 ? static_cast<uint64_t>(fraction * kWholeTurn) : 0;
}

static std::complex<float> ToRotation(uint64_t phase)
{
	const double angle = static_cast<double>(phase) / kWholeTurn * 2 * std::numbers::pi;
	return {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
}

FrequencyShifter::FrequencyShifter(double sampleRate) : _sampleRate(sampleRate) { _rotations.fill(1); }

void FrequencyShifter::SetShift(double hz)
{
	const uint64_t step = ToPhase(hz / _sampleRate);
	if (step == _step)
		return;
	_step = step;
	for (size_t i = 0; i < kPieceSamples; ++i)
		_rotations[i] = ToRotation(i * _step);
}

void FrequencyShifter::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	while (!input.empty())
	{
		const size_t count = std::min(input.size(), kPieceSamples);
		const std::complex<float> first = ToRotation(_phase);
		const base::Float8 firstRepeated = base::Float8::Repeat(first);
		size_t i = 0;
		for (; i + kComplexPerVector <= count; i += kComplexPerVector)
		{
			const base::Float8 rotation = ComplexMultiply(base::Float8::Load(&_rotations[i]), firstRepeated);
			ComplexMultiply(base::Float8::Load(&input[i]), rotation).Store(output + i);
		}
		for (; i < count; ++i)
			output[i] = input[i] * (_rotations[i] * first);
		_phase += count * _step;
		input = input.subspan(count);
		output += count;
	}
}

} // namespace dsp
