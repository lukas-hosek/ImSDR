// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// How much the place of the output changes the speed of the resampler
#include "Harness.hpp"
#include "dsp/Resampler.hpp"

int main()
{
	using harness::Complex;
	harness::Pin(0);
	const std::vector<Complex> input(256, Complex(0.3f, -0.1f));
	base::AlignedBuffer<Complex> output(4096);
	dsp::Resampler resampler(625e3, 384e3, 140e3, 4096);
	std::vector<double> all;
	for (size_t offset = 0; offset < 4096; offset += 64)
	{
		std::vector<double> rounds;
		for (int round = 0; round < 9; ++round)
		{
			const harness::Counter cycles;
			const uint64_t start = cycles.Read();
			int64_t results = 0;
			for (int i = 0; i < 200; ++i)
				results += resampler.Process(input, output.Data() + offset / sizeof(Complex));
			rounds.push_back(static_cast<double>(cycles.Read() - start) / static_cast<double>(results));
		}
		all.push_back(harness::Quantile(rounds, 0.5));
		std::printf("%5.1f%s", all.back(), offset % 1024 == 960 ? "\n" : " ");
	}
	std::printf("median %.1f, best %.1f, worst %.1f\n", harness::Quantile(all, 0.5), harness::Quantile(all, 0), harness::Quantile(all, 1));
}
