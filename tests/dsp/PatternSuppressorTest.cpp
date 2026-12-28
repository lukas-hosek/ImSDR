// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/PatternSuppressor.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Test.hpp"

#include <cstdint>
#include <cstdlib>
#include <random>
#include <vector>

// tests/test_pattern_suppressor.py checks the results

constexpr double kRate = 12e6;
constexpr size_t kWindow = 8 * 2 * dsp::PatternSuppressor::kPeriod; // components

// Noise with a pattern that is much stronger
static std::vector<int16_t> PatternWithNoise(size_t count, uint32_t seed)
{
	std::minstd_rand pattern(1);
	std::vector<int16_t> period(2 * dsp::PatternSuppressor::kPeriod);
	for (int16_t& value : period)
		value = static_cast<int16_t>(static_cast<int>(pattern() % 2001) - 1000);
	std::minstd_rand noise(seed);
	std::vector<int16_t> samples(count);
	for (size_t i = 0; i < count; ++i)
		samples[i] = static_cast<int16_t>(period[i % period.size()] + static_cast<int>(noise() % 21) - 10);
	return samples;
}

TEST(PatternIsRemovedWithoutAllocating)
{
	dsp::PatternSuppressor suppressor;
	suppressor.Reset(kRate);
	std::vector<int16_t> samples = PatternWithNoise(30 * kWindow, 1);
	const uint64_t before = test::AllocationCount();
	suppressor.Process(samples);
	CHECK_EQUAL(test::AllocationCount(), before);
	int highest = 0;
	for (size_t i = kWindow; i < samples.size(); ++i)
		highest = std::max(highest, std::abs(samples[i]));
	CHECK(highest <= 20); // the noise, and what the average has of it
}

TEST(PatternSuppressorBeginsEveryRunAsIfNew)
{
	const std::vector<int16_t> samples = PatternWithNoise(3 * kWindow, 2);
	dsp::PatternSuppressor fresh;
	fresh.Reset(kRate);
	std::vector<int16_t> expected = samples;
	fresh.Process(expected);

	dsp::PatternSuppressor used;
	used.Reset(kRate / 2);
	std::vector<int16_t> others = PatternWithNoise(2 * kWindow + 1000, 3);
	used.Process(others);
	used.Reset(kRate);
	std::vector<int16_t> result = samples;
	used.Process(result);
	CHECK(result == expected);
	CHECK(std::equal(result.begin(), result.begin() + kWindow, samples.begin())); // nothing is known yet
}
