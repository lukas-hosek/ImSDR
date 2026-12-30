// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/PowerNormalizer.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>

namespace dsp
{

using base::Float8;

constexpr float kLeastPower = 1e-12f; // silence stays silent

PowerNormalizer::PowerNormalizer(size_t reach, size_t maxSamples)
	: _reach(reach), _powers(maxSamples + 2 * reach + Float8::kSize)
{
}

void PowerNormalizer::Process(std::span<std::complex<float>> samples)
{
	const size_t count = samples.size();
	assert(count + 2 * _reach + Float8::kSize <= _powers.Size());
	float* const powers = _powers.Data() + _reach;
	size_t i = 0;
	for (; i + Float8::kSize <= count; i += Float8::kSize)
		ComplexPowers(Float8::Load(&samples[i]), Float8::Load(&samples[i + Float8::kComplexSize])).Store(powers + i);
	for (; i < count; ++i)
		powers[i] = std::norm(samples[i]);
	std::fill_n(powers + count, _reach + Float8::kSize, 0.0f);

	// The sum over the samples around each one. In double precision, so that errors don't add up either.
	double sum = 0;
	for (size_t k = 0; k < _reach; ++k)
		sum += powers[k];
	const Float8 length(static_cast<float>(2 * _reach + 1));
	const Float8 leastPower(kLeastPower);
	for (i = 0; i < count; i += Float8::kComplexSize)
	{
		std::array<float, Float8::kComplexSize> sums;
		for (size_t k = 0; k < sums.size(); ++k)
		{
			const float* const power = powers + i + k;
			sum += static_cast<double>(power[_reach]);
			sums[k] = static_cast<float>(sum);
			sum -= static_cast<double>(*(power - _reach));
		}
		const Float8 level = Sqrt(Max(Float8::RepeatPairs(sums.data()) / length, leastPower));
		if (i + Float8::kComplexSize <= count)
			(Float8::Load(&samples[i]) / level).Store(&samples[i]);
		else
		{
			std::array<float, Float8::kSize> levels;
			level.Store(levels.data());
			for (size_t k = i; k < count; ++k)
				samples[k] /= levels[2 * (k - i)];
		}
	}
}

} // namespace dsp
