// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
// What learning and subtracting the pattern costs. Build and run:
// g++ -std=c++23 -O3 -mavx2 -mfma Cost.cpp -o /dev/shm/airspy-spurs/cost && /dev/shm/airspy-spurs/cost
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <immintrin.h>
#include <random>
#include <vector>

constexpr size_t kPeriod = 12'288; // I and Q of 6144 samples
constexpr size_t kLine = 12; // IQ samples
constexpr int kWindow = 8;

struct Suppressor
{
	alignas(32) std::array<int32_t, kPeriod> sum = {};
	alignas(32) std::array<int16_t, kPeriod> table = {};
	alignas(32) std::array<float, kPeriod> pattern = {};
	alignas(32) std::array<float, kPeriod> dither = {};
	std::array<std::complex<float>, kLine * kLine> turns;
	std::array<float, kLine> variance = {};
	float misfit = 6;
	int count = 0;

	Suppressor()
	{
		std::mt19937 random(1);
		for (float& value : dither)
			value = std::uniform_real_distribution<float>(-0.5f, 0.5f)(random);
		for (size_t i = 0; i < turns.size(); ++i)
			turns[i] = std::polar(1.0f / kLine, static_cast<float>(-2 * M_PI * (i / kLine) * (i % kLine) / kLine));
	}

	void AddAndSubtract(int16_t* samples, size_t start, size_t length)
	{
		for (size_t i = 0; i < length; i += 16)
		{
			const __m256i values = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(samples + i));
			__m256i* const sums = reinterpret_cast<__m256i*>(sum.data() + start + i);
			const __m256i low = _mm256_cvtepi16_epi32(_mm256_castsi256_si128(values));
			const __m256i high = _mm256_cvtepi16_epi32(_mm256_extracti128_si256(values, 1));
			_mm256_storeu_si256(sums, _mm256_add_epi32(_mm256_loadu_si256(sums), low));
			_mm256_storeu_si256(sums + 1, _mm256_add_epi32(_mm256_loadu_si256(sums + 1), high));
			const __m256i learnt = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(table.data() + start + i));
			_mm256_storeu_si256(reinterpret_cast<__m256i*>(samples + i), _mm256_subs_epi16(values, learnt));
		}
	}

	template <class T>
	std::array<std::complex<float>, kLine> Lines(const T* values, float scale) const
	{
		std::array<float, 2 * kLine> fold = {};
		for (size_t i = 0; i < kPeriod; i += 2 * kLine)
			for (size_t k = 0; k < 2 * kLine; ++k)
				fold[k] += static_cast<float>(values[i + k]);
		std::array<std::complex<float>, kLine> lines = {};
		for (size_t line = 0; line < kLine; ++line)
			for (size_t k = 0; k < kLine; ++k)
				lines[line] += turns[line * kLine + k] * std::complex(fold[2 * k], fold[2 * k + 1]) * scale;
		return lines;
	}

	void Update()
	{
		constexpr float kScale = 1.0f / kWindow;
		const auto measured = Lines(sum.data(), kScale * 2 * kLine / kPeriod);
		const auto expected = Lines(pattern.data(), 2.0f * kLine / kPeriod);
		float total = 0;
		++count;
		for (size_t line = 0; line < kLine; ++line)
		{
			const float error = std::norm(measured[line] - expected[line]);
			total += error / std::max(variance[line], 1e-6f);
			variance[line] += std::max(1.0f / static_cast<float>(count), 0.05f) * (error - variance[line]);
		}
		misfit += (total - misfit) / 4;
		const float weight = std::max(1.0f / static_cast<float>(count), 0.0137f);
		for (size_t i = 0; i < kPeriod; ++i)
		{
			pattern[i] += weight * (static_cast<float>(sum[i]) * kScale - pattern[i]);
			table[i] = static_cast<int16_t>(_mm_cvtss_si32(_mm_set_ss(pattern[i] + dither[i])));
		}
		sum.fill(0);
	}
};

int main()
{
	using Clock = std::chrono::steady_clock;
	constexpr size_t kTransfer = 131'072;
	std::mt19937 random(2);
	std::normal_distribution<float> noise(0, 20);
	std::vector<int16_t> samples(kTransfer * 8);
	for (int16_t& value : samples)
		value = static_cast<int16_t>(noise(random));
	static Suppressor suppressor;
	double best = 1e9;
	double longest = 0;
	for (int round = 0; round < 7; ++round)
	{
		size_t position = 0;
		int periods = 0;
		const auto begin = Clock::now();
		for (size_t done = 0, at = 0; done < 24'000'000; done += kTransfer, at = (at + kTransfer) % samples.size())
			for (size_t i = 0; i < kTransfer;)
			{
				const size_t length = std::min(kPeriod - position, kTransfer - i);
				suppressor.AddAndSubtract(samples.data() + at + i, position, length);
				i += length;
				position += length;
				if (position < kPeriod)
					continue;
				position = 0;
				if (++periods % kWindow == 0)
				{
					const auto start = Clock::now();
					suppressor.Update();
					longest = std::max(longest, std::chrono::duration<double, std::micro>(Clock::now() - start).count());
				}
			}
		best = std::min(best, std::chrono::duration<double>(Clock::now() - begin).count());
	}
	std::printf("%.2f %% of a core at 12 MS/s, the longest update took %.0f us (%d)\n", best * 100, longest, samples[5]);
}
