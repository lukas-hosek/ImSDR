// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/FrequencyShifter.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr double kWholeTurn = 0x1p64;

static uint64_t ToPhase(double turns)
{
	const double fraction = turns - std::floor(turns);
	// A tiny negative number is rounded to a whole turn
	return fraction < 1 ? static_cast<uint64_t>(fraction * kWholeTurn) : 0;
}

static std::complex<double> ToRotation(uint64_t phase)
{
	return std::polar(1.0, static_cast<double>(phase) / kWholeTurn * 2 * std::numbers::pi);
}

FrequencyShifter::FrequencyShifter(double sampleRate)
	: _sampleRate(sampleRate), _real(2 * kPieceSamples), _imaginary(2 * kPieceSamples)
{
	std::ranges::fill(_real.Span(), 1.0f);
}

void FrequencyShifter::SetShift(double hz)
{
	const uint64_t step = ToPhase(hz / _sampleRate);
	if (step == _step)
		return;
	_step = step;
	_pieceRotation = ToRotation(kPieceSamples * _step);
	for (size_t i = 0; i < kPieceSamples; ++i)
	{
		const std::complex<float> rotation(ToRotation(i * _step));
		_real[2 * i] = _real[2 * i + 1] = rotation.real();
		_imaginary[2 * i] = _imaginary[2 * i + 1] = rotation.imag();
	}
}

void FrequencyShifter::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	const float* const reals = _real.Data();
	const float* const imaginaries = _imaginary.Data();
	// Calculated anew for each call, in double precision, so errors don't add up
	std::complex<double> first = ToRotation(_phase);
	_phase += input.size() * _step;
	while (!input.empty())
	{
		const base::Float8 firstReal(static_cast<float>(first.real()));
		const base::Float8 firstImaginary(static_cast<float>(first.imag()));
		const auto turn = [=](const std::complex<float>* samples, size_t i)
		{
			const base::Float8 real = base::Float8::Load(reals + 2 * i);
			const base::Float8 imaginary = base::Float8::Load(imaginaries + 2 * i);
			return ComplexMultiply(base::Float8::Load(samples), real * firstReal - imaginary * firstImaginary,
				MultiplyAdd(real, firstImaginary, imaginary * firstReal));
		};
		const size_t count = std::min(input.size(), kPieceSamples);
		size_t i = 0;
		for (; i + base::Float8::kComplexSize <= count; i += base::Float8::kComplexSize)
			turn(&input[i], i).Store(output + i);
		if (i < count)
		{
			std::array<std::complex<float>, base::Float8::kComplexSize> last = {};
			std::copy_n(&input[i], count - i, last.begin());
			turn(last.data(), i).Store(last.data());
			std::copy_n(last.begin(), count - i, output + i);
		}
		first *= _pieceRotation;
		input = input.subspan(count);
		output += count;
	}
}

} // namespace dsp
