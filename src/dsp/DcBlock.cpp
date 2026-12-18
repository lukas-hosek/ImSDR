// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/DcBlock.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace dsp
{

constexpr size_t kPieceLength = 256;
constexpr double kTimeConstant = 0.02; // seconds: removes about 8 Hz on both sides of the centre

static std::complex<float> Average(std::span<const std::complex<float>> samples)
{
	base::Float8 sum;
	size_t i = 0;
	for (; i + base::Float8::kComplexSize <= samples.size(); i += base::Float8::kComplexSize)
		sum += base::Float8::Load(&samples[i]);
	std::complex<float> total = sum.ComplexSum();
	for (; i < samples.size(); ++i)
		total += samples[i];
	return total / static_cast<float>(samples.size());
}

// Subtracts start from the first sample, and one more step from each one after it
static void SubtractRamp(std::span<std::complex<float>> samples, std::complex<float> start, std::complex<float> step)
{
	std::array<std::complex<float>, base::Float8::kComplexSize> first;
	std::array<std::complex<float>, base::Float8::kComplexSize> increment;
	for (size_t i = 0; i < base::Float8::kComplexSize; ++i)
	{
		first[i] = start + static_cast<float>(i) * step;
		increment[i] = static_cast<float>(base::Float8::kComplexSize) * step;
	}
	base::Float8 ramp = base::Float8::Load(first.data());
	const base::Float8 increments = base::Float8::Load(increment.data());

	size_t i = 0;
	for (; i + base::Float8::kComplexSize <= samples.size(); i += base::Float8::kComplexSize)
	{
		(base::Float8::Load(&samples[i]) - ramp).Store(&samples[i]);
		ramp += increments;
	}
	for (; i < samples.size(); ++i)
		samples[i] -= start + static_cast<float>(i) * step;
}

void DcBlock::Process(std::span<std::complex<float>> samples)
{
	while (!samples.empty())
	{
		const std::span<std::complex<float>> piece = samples.first(std::min(samples.size(), kPieceLength));
		const std::complex<float> average = Average(piece);
		// Without this, the constant part would fade out slowly at the start of every run
		if (!_hasAverage)
			_average = average;
		_hasAverage = true;

		const double pieceSeconds = static_cast<double>(piece.size()) / _sampleRate;
		const float weight = static_cast<float>(1 - std::exp(-pieceSeconds / kTimeConstant));
		const std::complex<float> next = _average + weight * (average - _average);
		SubtractRamp(piece, _average, (next - _average) / static_cast<float>(piece.size()));
		_average = next;
		samples = samples.subspan(piece.size());
	}
}

} // namespace dsp
