// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// Measures variants of a routine against each other. They take turns on one pinned core, so that whatever else the
// computer does hits all of them alike, and the median counts.

#include "Counters.hpp"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace harness
{

struct Variant
{
	std::string name;
	std::function<void()> run;
	std::vector<double> cycles = {}; // for each unit, one for each round
	std::vector<double> instructions = {};
};

inline double Quantile(std::vector<double> values, double share)
{
	std::ranges::sort(values);
	return values[static_cast<size_t>(share * static_cast<double>(values.size() - 1) + 0.5)];
}

// units: how many samples, symbols or bits each call works on
inline void Compare(const char* title, std::vector<Variant> variants, double units, int rounds = 40)
{
	Pin(3);
	const Counters counters;
	for (int round = -1; round < rounds; ++round) // the first one only warms up
	{
		for (Variant& variant : variants)
		{
			const Counters::Values before = counters.Read();
			variant.run();
			const Counters::Values after = counters.Read();
			if (round < 0)
				continue;
			variant.cycles.push_back(static_cast<double>(after[0] - before[0]) / units);
			variant.instructions.push_back(static_cast<double>(after[1] - before[1]) / units);
		}
	}
	std::printf("%-52s %8s %17s %7s %6s %8s\n", title, "cycles", "(middle half)", "instr", "IPC", "faster");
	const double first = Quantile(variants[0].cycles, 0.5);
	for (const Variant& variant : variants)
	{
		const double cycles = Quantile(variant.cycles, 0.5);
		const double instructions = Quantile(variant.instructions, 0.5);
		std::printf("%-52s %8.2f %8.2f-%8.2f %7.1f %6.2f %7.2fx\n", variant.name.c_str(), cycles,
			Quantile(variant.cycles, 0.25), Quantile(variant.cycles, 0.75), instructions, instructions / cycles,
			first / cycles);
	}
	std::printf("\n");
}

} // namespace harness
