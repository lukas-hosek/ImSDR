// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include <linux/perf_event.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace harness
{

// The CPU's counters for the calling thread, without the kernel's part. All are read at the same moment.
class Counters final
{
public:
	enum Event { kCycles, kInstructions, kBranchMisses, kCacheMisses, kEventCount };
	using Values = std::array<uint64_t, kEventCount>;

	Counters()
	{
		constexpr std::array<uint64_t, kEventCount> kEvents = {PERF_COUNT_HW_CPU_CYCLES, PERF_COUNT_HW_INSTRUCTIONS,
			PERF_COUNT_HW_BRANCH_MISSES, PERF_COUNT_HW_CACHE_MISSES};
		for (size_t i = 0; i < kEvents.size(); ++i)
		{
			perf_event_attr attributes = {};
			attributes.type = PERF_TYPE_HARDWARE;
			attributes.size = sizeof(attributes);
			attributes.config = kEvents[i];
			attributes.exclude_kernel = 1;
			attributes.read_format = PERF_FORMAT_GROUP;
			_files[i] = static_cast<int>(syscall(SYS_perf_event_open, &attributes, 0, -1, i == 0 ? -1 : _files[0], 0));
			_isOpen = _isOpen && _files[i] >= 0;
		}
	}

	~Counters()
	{
		for (const int file : _files)
		{
			if (file >= 0)
				close(file);
		}
	}

	Counters(const Counters&) = delete;
	Counters& operator=(const Counters&) = delete;

	bool IsOpen() const { return _isOpen; }

	Values Read() const
	{
		std::array<uint64_t, kEventCount + 1> buffer{}; // the number of values comes first
		Values values{};
		if (_isOpen && read(_files[0], buffer.data(), sizeof(buffer)) == sizeof(buffer))
		{
			for (size_t i = 0; i < values.size(); ++i)
				values[i] = buffer[i + 1];
		}
		return values;
	}

private:
	std::array<int, kEventCount> _files{-1, -1, -1, -1};
	bool _isOpen = true;
};

inline void Pin(int cpu)
{
	cpu_set_t cpus;
	CPU_ZERO(&cpus);
	CPU_SET(cpu, &cpus);
	sched_setaffinity(0, sizeof(cpus), &cpus);
}

} // namespace harness
