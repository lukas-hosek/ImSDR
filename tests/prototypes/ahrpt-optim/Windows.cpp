// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Decodes windows of synthetic AHRPT on one core, one kind of signal after the other, and prints what each costs:
// windows [case] [rounds]. With a case and many rounds, it is what `perf record` looks at.

#include "Counters.hpp"
#include "base/Simd.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"
#include "support/AhrptSignal.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

using modules::MetopAhrptDecoder;
using Complex = std::complex<float>;

struct Case
{
	const char* name;
	double esN0;
	ptrdiff_t lossEvery; // samples, 0 for no losses
};

// Different ones, together larger than the L2 cache
constexpr size_t kWindows = 4;
constexpr Case kCases[] = {{"10 dB", 10, 0}, {"5 dB", 5, 0}, {"4 dB", 4, 0}, {"10 dB with losses", 10, 88'000},
	{"4 dB with losses", 4, 88'000}, {"no signal", -30, 0}};

int main(int argc, char** argv)
{
	const int only = argc > 1 ? std::atoi(argv[1]) : -1;
	const int rounds = argc > 2 ? std::atoi(argv[2]) : 8;
	harness::Pin(3);
	base::FlushTinyNumbersToZero(); // like the decode threads
	const harness::Counters counters;
	if (!counters.IsOpen())
		std::puts("no counters: kernel.perf_event_paranoid has to be 1 or less");
	const test::AhrptSignal signal(static_cast<size_t>(static_cast<double>(
		MetopAhrptDecoder::kWindowSamples + (kWindows + 1) * MetopAhrptDecoder::kWindowStep) / MetopAhrptDecoder::kFrameSamples));
	const auto decoder = std::make_unique<MetopAhrptDecoder>();
	const auto result = std::make_unique<MetopAhrptDecoder::Result>();
	// So that windows of any size can be compared
	constexpr double kScale = 262'144.0 / MetopAhrptDecoder::kWindowStep;
	std::printf("%-20s %9s %10s %10s %6s %14s %14s %7s\n", "for 24 new frames", "ms", "Mcycles", "Minstr", "IPC",
		"branch misses", "LLC misses", "frames");
	for (int number = 0; number < static_cast<int>(std::size(kCases)); ++number)
	{
		if (only >= 0 && only != number)
			continue;
		const Case& each = kCases[number];
		std::vector<Complex> samples = signal.Samples(MetopAhrptDecoder::kSampleRate, each.esN0, 20e3);
		constexpr ptrdiff_t kMissing = 100;
		const ptrdiff_t end = each.lossEvery > 0 ? std::ssize(samples) - 100'000 : 0;
		for (ptrdiff_t place = each.lossEvery / 3; place < end; place += each.lossEvery)
			samples.erase(samples.begin() + place, samples.begin() + place + kMissing);

		std::vector<std::pair<double, harness::Counters::Values>> costs;
		size_t frames = 0;
		for (int round = -1; round < rounds; ++round) // the first one only warms up
		{
			for (size_t window = 0; window < kWindows; ++window)
			{
				const std::span<const Complex> part =
					std::span(samples).subspan(window * MetopAhrptDecoder::kWindowStep, MetopAhrptDecoder::kWindowSamples);
				const auto time = std::chrono::steady_clock::now();
				const harness::Counters::Values before = counters.Read();
				decoder->Decode(part, *result);
				harness::Counters::Values values = counters.Read();
				const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - time).count();
				if (round < 0)
				{
					for (const modules::MetopAhrptFrame& frame : result->frames.Frames())
						frames += frame.isGood ? 1 : 0;
					continue;
				}
				for (size_t i = 0; i < values.size(); ++i)
					values[i] -= before[i];
				costs.emplace_back(ms, values);
			}
		}
		// The medians
		const auto middle = [&costs](auto&& get)
		{
			std::vector<double> all;
			for (const auto& cost : costs)
				all.push_back(static_cast<double>(get(cost)));
			std::ranges::nth_element(all, all.begin() + std::ssize(all) / 2);
			return all[all.size() / 2];
		};
		const auto counted = [&middle](size_t event)
		{
			return middle([event](const auto& cost) { return cost.second[event]; });
		};
		const double cycles = counted(harness::Counters::kCycles);
		const double instructions = counted(harness::Counters::kInstructions);
		std::printf("%-20s %9.2f %10.2f %10.2f %6.2f %14.0f %14.0f %7.1f\n", each.name,
			kScale * middle([](const auto& cost) { return cost.first; }), kScale * cycles / 1e6, kScale * instructions / 1e6,
			cycles > 0 ? instructions / cycles : 0, kScale * counted(harness::Counters::kBranchMisses),
			kScale * counted(harness::Counters::kCacheMisses), kScale * static_cast<double>(frames) / kWindows);
	}
}
