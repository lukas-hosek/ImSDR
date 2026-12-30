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
	: _reach(reach), _powers((maxSamples + kBlockSamples - 1) / kBlockSamples + 2 * reach + 1)
{
}

void PowerNormalizer::Process(std::span<std::complex<float>> samples)
{
	const size_t whole = samples.size() / kBlockSamples;
	std::array<std::complex<float>, kBlockSamples> rest{};
	std::ranges::copy(samples.subspan(whole * kBlockSamples), rest.begin());
	const size_t blocks = whole + (samples.size() % kBlockSamples != 0 ? 1 : 0);
	assert(blocks + 2 * _reach + 1 <= _powers.size());
	const auto blockAt = [&](size_t block) { return block < whole ? &samples[block * kBlockSamples] : rest.data(); };
	float* const powers = _powers.data() + _reach;
	for (size_t block = 0; block < blocks; ++block)
		powers[block] = PowerOf(blockAt(block));
	std::fill_n(powers + blocks, _reach + 1, 0.0f);

	// The sum over the blocks around the start of one. In double precision, so that errors don't add up either.
	double sum = 0;
	for (size_t block = 0; block < _reach; ++block)
		sum += static_cast<double>(powers[block]);
	const double scale = 1 / static_cast<double>(2 * _reach * kBlockSamples);
	const auto gain = [&] { return 1 / std::sqrt(std::max(static_cast<float>(sum * scale), kLeastPower)); };
	float current = gain();
	for (size_t block = 0; block < blocks; ++block)
	{
		sum += static_cast<double>(powers[block + _reach]);
		sum -= static_cast<double>(_powers[block]);
		const float next = gain();
		Amplify(blockAt(block), current, next);
		current = next;
	}
	std::copy_n(rest.begin(), samples.size() % kBlockSamples, samples.subspan(whole * kBlockSamples).begin());
}

float PowerNormalizer::PowerOf(const std::complex<float>* block)
{
	Float8 sum;
	for (size_t i = 0; i < kBlockSamples; i += Float8::kComplexSize)
	{
		const Float8 samples = Float8::Load(block + i);
		sum = MultiplyAdd(samples, samples, sum);
	}
	return sum.Sum();
}

void PowerNormalizer::Amplify(std::complex<float>* block, float gain, float nextGain)
{
	static constexpr std::array<float, Float8::kComplexSize> kPlaces = {0, 1, 2, 3};
	const float step = (nextGain - gain) / static_cast<float>(kBlockSamples);
	const Float8 gains = MultiplyAdd(Float8::RepeatPairs(kPlaces.data()), Float8(step), Float8(gain));
	for (size_t i = 0; i < kBlockSamples; i += Float8::kComplexSize)
		(Float8::Load(block + i) * (gains + Float8(static_cast<float>(i) * step))).Store(block + i);
}

} // namespace dsp
