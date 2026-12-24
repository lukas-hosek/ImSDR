// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// How long it takes to make a radio, with the design of all of its filters: Start
#include "modules/demods/radio/RadioChain.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

int main()
{
	for (const double sampleRate : {2.4e6, 10e6, 20e6})
	{
		std::vector<double> times;
		for (int i = 0; i < 15; ++i)
		{
			const auto start = std::chrono::steady_clock::now();
			const modules::RadioChain chain({.sampleRate = sampleRate, .maxBlockSamples = 65'536});
			times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
		}
		std::ranges::sort(times);
		std::printf("%.1f MS/s: first %.2f ms, median %.2f ms\n", sampleRate / 1e6, times.back(), times[7]);
	}
}
