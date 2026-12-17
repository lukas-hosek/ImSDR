// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/FmDemodulator.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <numbers>

namespace dsp
{

constexpr size_t kSamplesAtOnce = base::Float8::kSize;

FmDemodulator::FmDemodulator(double sampleRate, double deviation)
	: _scale(static_cast<float>(sampleRate / (2 * std::numbers::pi * deviation)))
{
}

void FmDemodulator::Process(std::span<const std::complex<float>> samples, float* levels)
{
	if (samples.empty())
		return;
	// How far each of eight samples is turned against the one before it. previous is the one before the first.
	const auto calculate = [this](const std::complex<float>* previous)
	{
		constexpr size_t kHalf = kSamplesAtOnce / 2;
		const auto [real, imaginary] =
			SplitRealImaginary(base::Float8::Load(previous + 1), base::Float8::Load(previous + 1 + kHalf));
		const auto [previousReal, previousImaginary] =
			SplitRealImaginary(base::Float8::Load(previous), base::Float8::Load(previous + kHalf));
		return base::Float8(_scale) * Angle(MultiplyAdd(real, previousReal, imaginary * previousImaginary),
			imaginary * previousReal - real * previousImaginary);
	};

	// The first ones need the last sample of the call before
	std::array<std::complex<float>, kSamplesAtOnce + 1> start = {_last};
	std::array<float, kSamplesAtOnce> result;
	const size_t startCount = std::min(samples.size(), kSamplesAtOnce);
	std::copy_n(samples.begin(), startCount, start.begin() + 1);
	calculate(start.data()).Store(result.data());
	std::copy_n(result.begin(), startCount, levels);

	size_t i = startCount;
	for (; i + kSamplesAtOnce <= samples.size(); i += kSamplesAtOnce)
		calculate(&samples[i - 1]).Store(levels + i);
	if (i < samples.size())
	{
		std::array<std::complex<float>, kSamplesAtOnce + 1> end = {};
		std::copy(&samples[i - 1], samples.data() + samples.size(), end.begin());
		calculate(end.data()).Store(result.data());
		std::copy_n(result.begin(), samples.size() - i, levels + i);
	}
	_last = samples.back();
}

} // namespace dsp
