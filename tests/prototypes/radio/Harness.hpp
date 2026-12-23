// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// Measures variants of a routine against each other, under the conditions of a radio's thread: pinned to one core,
// with blocks that change from call to call, as those of the pool do. The variants take turns, so that whatever else
// the computer does hits all of them alike.

#include <algorithm>
#include <chrono>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <numbers>
#include <random>
#include <string>
#include <vector>

#include <linux/perf_event.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace harness
{

using Complex = std::complex<float>;

struct Variant
{
	std::string name;
	std::function<void()> run;
	std::vector<double> cycles = {}; // per sample, one for each round
};

// Of the calling thread
class Counter final
{
public:
	explicit Counter(uint64_t event = PERF_COUNT_HW_CPU_CYCLES)
	{
		perf_event_attr attributes = {};
		attributes.type = PERF_TYPE_HARDWARE;
		attributes.size = sizeof(attributes);
		attributes.config = event;
		attributes.exclude_kernel = 1;
		_file = static_cast<int>(syscall(SYS_perf_event_open, &attributes, 0, -1, -1, 0));
		if (_file < 0)
			std::perror("perf_event_open");
	}
	~Counter() { close(_file); }
	uint64_t Read() const
	{
		uint64_t value = 0;
		return read(_file, &value, sizeof(value)) == sizeof(value) ? value : 0;
	}

private:
	int _file = -1;
};

inline void Pin(int cpu)
{
	cpu_set_t cpus;
	CPU_ZERO(&cpus);
	CPU_SET(cpu, &cpus);
	sched_setaffinity(0, sizeof(cpus), &cpus);
}

inline double Quantile(std::vector<double> values, double share)
{
	std::ranges::sort(values);
	return values[static_cast<size_t>(share * static_cast<double>(values.size() - 1) + 0.5)];
}

// samples: how many each call of run() works on, by which the cycles are divided. sampleRate: of those samples, for
// the share of a core at 3.6 GHz. The first variant is what the others are compared with.
inline void Compare(const char* title, std::vector<Variant>& variants, double samples, double sampleRate, int rounds)
{
	constexpr double kClock = 3.6e9;
	Pin(3);
	const Counter counter;
	for (int round = -1; round < rounds; ++round) // the first one only warms up
	{
		for (Variant& variant : variants)
		{
			const uint64_t start = counter.Read();
			variant.run();
			const uint64_t cycles = counter.Read() - start;
			if (round >= 0)
				variant.cycles.push_back(static_cast<double>(cycles) / samples);
		}
	}
	std::printf("%-46s %13s %17s %9s %8s\n", title, "cycles/sample", "(middle half)", "% of core", "faster");
	const double first = Quantile(variants[0].cycles, 0.5);
	for (const Variant& variant : variants)
	{
		const double middle = Quantile(variant.cycles, 0.5);
		std::printf("%-46s %13.3f %8.3f-%8.3f %9.3f %7.2fx\n", variant.name.c_str(), middle,
			Quantile(variant.cycles, 0.25), Quantile(variant.cycles, 0.75), 100 * middle * sampleRate / kClock,
			first / middle);
	}
	std::printf("\n");
}

// FM stations in stereo with RDS-like data all over the span, a carrier with AM, and noise. It repeats after 0.1 s
// without a step, so that the pilot tones go on.
inline std::vector<Complex> GenerateBand(double sampleRate)
{
	constexpr double kSeconds = 0.1;
	constexpr double kTurn = 2 * std::numbers::pi;
	const size_t count = static_cast<size_t>(std::lround(kSeconds * sampleRate));
	std::vector<Complex> band(count);
	std::minstd_rand random(1);
	std::normal_distribution<float> noise(0, 1e-3f);
	const std::vector<double> stations = {-0.38, -0.31, -0.2, -0.12, 0.05, 0.1, 0.22, 0.3, 0.41}; // of the span
	std::vector<double> phases(stations.size());
	for (size_t i = 0; i < count; ++i)
	{
		const double time = static_cast<double>(i) / sampleRate;
		std::complex<double> sum(noise(random), noise(random));
		for (size_t s = 0; s < stations.size(); ++s)
		{
			const double tone = 1000.0 + 200.0 * static_cast<double>(s);
			const double pilot = kTurn * 19'000 * time;
			const double left = std::sin(kTurn * tone * time);
			const double bit = std::sin(kTurn * 1187.5 * 0.8 * time) > 0 ? 1 : -1; // 95 periods in 0.1 s
			const double multiplex =
				0.4 * left * (1 + std::sin(2 * pilot)) + 0.09 * std::sin(pilot) + 0.05 * bit * std::sin(3 * pilot);
			const double offset = std::round(stations[s] * sampleRate / 10) * 10;
			sum += 0.08 * std::polar(1.0, phases[s] + kTurn * std::remainder(offset * time, 1.0));
			phases[s] += kTurn * 75'000 * multiplex / sampleRate;
		}
		const double am = 0.05 * (1 + 0.5 * std::sin(kTurn * 700 * time));
		sum += am * std::polar(1.0, kTurn * std::remainder(std::round(0.15 * sampleRate / 10) * 10 * time, 1.0));
		band[i] = Complex(sum);
	}
	return band;
}

// The same, from a file in memory once it has been made
inline std::vector<Complex> MakeBand(double sampleRate)
{
	const std::string path = "/dev/shm/imsdr-band-" + std::to_string(std::lround(sampleRate)) + ".cf32";
	std::vector<Complex> band(static_cast<size_t>(std::lround(0.1 * sampleRate)));
	if (std::FILE* const file = std::fopen(path.c_str(), "rb"))
	{
		const size_t count = std::fread(band.data(), sizeof(Complex), band.size(), file);
		std::fclose(file);
		if (count == band.size())
			return band;
	}
	band = GenerateBand(sampleRate);
	if (std::FILE* const file = std::fopen(path.c_str(), "wb"))
	{
		std::fwrite(band.data(), sizeof(Complex), band.size(), file);
		std::fclose(file);
	}
	return band;
}

} // namespace harness
