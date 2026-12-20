// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/SignalLevel.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <cmath>

namespace dsp
{

SignalLevel MeasureLevel(std::span<const std::complex<float>> samples)
{
	if (samples.empty())
		return {};
	base::Float8 powers;
	base::Float8 peaks;
	size_t i = 0;
	for (; i + base::Float8::kComplexSize <= samples.size(); i += base::Float8::kComplexSize)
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

SignalLevel MeasureLevel(std::span<const int16_t> samples)
{
	constexpr float kFullScale = 32768;
	// So few that a float is still exact enough for their sum
	constexpr size_t kPieceLength = 4096;
	double power = 0;
	float peak = 0;
	for (size_t start = 0; start < samples.size(); start += kPieceLength)
	{
		const std::span<const int16_t> piece = samples.subspan(start, std::min(kPieceLength, samples.size() - start));
		base::Float8 powers;
		base::Float8 peaks;
		size_t i = 0;
		for (; i + base::Float8::kSize <= piece.size(); i += base::Float8::kSize)
		{
			const base::Float8 values = base::Float8::Load(&piece[i]);
			powers = MultiplyAdd(values, values, powers);
			peaks = Max(peaks, Abs(values));
		}
		power += powers.Sum();
		peak = std::max(peak, peaks.HighestElement());
		for (; i < piece.size(); ++i)
		{
			const float value = std::abs(static_cast<float>(piece[i]));
			power += value * value;
			peak = std::max(peak, value);
		}
	}
	// A real carrier has only half the power of a complex one
	const double average = samples.empty() ? 0 : 2 * power / static_cast<double>(samples.size());
	return {.power = static_cast<float>(average / (kFullScale * kFullScale)), .peak = peak / kFullScale};
}

} // namespace dsp
