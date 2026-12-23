// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// Measures variants of a routine against each other, under the conditions of the Airspy's thread: pinned to one core,
// with buffers that change from call to call, as those of USB and of the block pool do. The variants take turns, so
// that whatever else the computer does hits all of them alike.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include <linux/perf_event.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace harness
{

constexpr size_t kTransferSamples = 98'304; // real samples in one of libairspy's transfers, with packing
constexpr double kSampleRate = 20e6; // real samples
constexpr int kBuffers = 16;

struct Variant
{
	std::string name;
	std::function<void(int buffer)> run; // one transfer
	std::vector<double> cycles = {}; // per real sample, one for each round
	std::vector<double> seconds = {}; // for one second of the signal
};

class CycleCounter final
{
public:
	CycleCounter()
	{
		perf_event_attr attributes = {};
		attributes.type = PERF_TYPE_HARDWARE;
		attributes.size = sizeof(attributes);
		attributes.config = PERF_COUNT_HW_CPU_CYCLES;
		attributes.exclude_kernel = 1;
		_file = static_cast<int>(syscall(SYS_perf_event_open, &attributes, 0, -1, -1, 0));
		if (_file < 0)
			std::perror("perf_event_open");
	}
	uint64_t Read() const
	{
		uint64_t value = 0;
		return read(_file, &value, sizeof(value)) == sizeof(value) ? value : 0;
	}

private:
	int _file = -1;
};

inline double Quantile(std::vector<double> values, double share)
{
	std::ranges::sort(values);
	return values[static_cast<size_t>(share * static_cast<double>(values.size() - 1) + 0.5)];
}

// The first variant is what the others are compared with
inline void Compare(std::vector<Variant>& variants, int rounds)
{
	cpu_set_t cpus;
	CPU_ZERO(&cpus);
	CPU_SET(3, &cpus);
	sched_setaffinity(0, sizeof(cpus), &cpus);
	const CycleCounter counter;
	for (int round = -1; round < rounds; ++round) // the first one only warms up
	{
		for (Variant& variant : variants)
		{
			const auto start = std::chrono::steady_clock::now();
			const uint64_t startCycles = counter.Read();
			for (int buffer = 0; buffer < kBuffers; ++buffer)
				variant.run(buffer);
			const uint64_t cycles = counter.Read() - startCycles;
			const std::chrono::duration<double> duration = std::chrono::steady_clock::now() - start;
			if (round < 0)
				continue;
			variant.cycles.push_back(static_cast<double>(cycles) / (kBuffers * kTransferSamples));
			variant.seconds.push_back(duration.count() * kSampleRate / (kBuffers * kTransferSamples));
		}
	}
	std::printf("%-44s %14s %17s %10s %8s\n", "variant", "cycles/sample", "(middle half)", "% of core", "faster");
	const double first = Quantile(variants[0].cycles, 0.5);
	for (const Variant& variant : variants)
	{
		const double middle = Quantile(variant.cycles, 0.5);
		std::printf("%-44s %14.3f %8.3f-%8.3f %10.2f %7.2fx\n", variant.name.c_str(), middle,
			Quantile(variant.cycles, 0.25), Quantile(variant.cycles, 0.75), 100 * Quantile(variant.seconds, 0.5),
			first / middle);
	}
}

} // namespace harness
