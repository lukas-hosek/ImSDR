// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/SignalLevel.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <cmath>

namespace dsp
{

constexpr size_t kComplexPerVector = base::Float8::kSize / 2;

SignalLevel MeasureLevel(std::span<const std::complex<float>> samples)
{
	if (samples.empty())
		return {};
	base::Float8 powers;
	base::Float8 peaks;
	size_t i = 0;
	for (; i + kComplexPerVector <= samples.size(); i += kComplexPerVector)
	{
		const base::Float8 values = base::Float8::Load(&samples[i]);
		powers = MultiplyAdd(values, values, powers);
		peaks = Max(peaks, Abs(values));
	}
	SignalLevel level{.power = powers.Sum(), .peak = peaks.HighestElement()};
	for (; i < samples.size(); ++i)
	{
		level.power += std::norm(samples[i]);
		level.peak = std::max({level.peak, std::abs(samples[i].real()), std::abs(samples[i].imag())});
	}
	level.power /= static_cast<float>(samples.size());
	return level;
}

} // namespace dsp
