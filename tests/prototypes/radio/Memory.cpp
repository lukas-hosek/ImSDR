// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// How fast a core reads the blocks of the DSP stream from the L3 cache, before it calculates anything
#include "Harness.hpp"

#include <immintrin.h>

using harness::Complex;

template <int kDistance, _mm_hint kHint>
static void ReadAll(const std::vector<Complex>& band, size_t count)
{
	const char* const data = reinterpret_cast<const char*>(band.data());
	__m256 sum = _mm256_setzero_ps();
	__m256 other = sum;
	for (size_t i = 0; i < count * sizeof(Complex); i += 64)
	{
		if constexpr (kDistance > 0)
			_mm_prefetch(data + i + kDistance, kHint);
		sum = _mm256_or_ps(sum, _mm256_loadu_ps(reinterpret_cast<const float*>(data + i)));
		other = _mm256_or_ps(other, _mm256_loadu_ps(reinterpret_cast<const float*>(data + i + 32)));
	}
	static volatile float sink;
	sink = _mm256_cvtss_f32(_mm256_or_ps(sum, other));
}

int main()
{
	const std::vector<Complex> band = harness::MakeBand(10e6);
	for (const size_t count : {size_t{2'000}, size_t{16'000}, size_t{250'000}, size_t{990'000}})
	{
		const int times = static_cast<int>(990'000 / count);
		const auto repeat = [&, times](auto read)
		{
			return [&, times, read] { for (int i = 0; i < times; ++i) read(); };
		};
		std::vector<harness::Variant> list = {
			{"only reading", repeat([&, count] { ReadAll<0, _MM_HINT_T0>(band, count); })},
			{"prefetching 512 bytes ahead", repeat([&, count] { ReadAll<512, _MM_HINT_T0>(band, count); })},
			{"prefetching 1024 bytes ahead", repeat([&, count] { ReadAll<1024, _MM_HINT_T0>(band, count); })},
			{"prefetching 2048 bytes ahead", repeat([&, count] { ReadAll<2048, _MM_HINT_T0>(band, count); })},
			{"prefetching 4096 bytes ahead", repeat([&, count] { ReadAll<4096, _MM_HINT_T0>(band, count); })},
		};
		const std::string title = "Reading " + std::to_string(count * sizeof(Complex) / 1024) + " KB";
		harness::Compare(title.c_str(), list, static_cast<double>(count) * times, 10e6, 60);
	}
}
