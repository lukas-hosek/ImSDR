// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Process.hpp"
#include "support/Test.hpp"

#include <thread>

using namespace std::chrono_literals;

// Only while it computes, not while it sleeps
TEST(UsedCpuTimeCountsAllThreads)
{
	const std::chrono::nanoseconds before = platform::UsedCpuTime();
	std::this_thread::sleep_for(100ms);
	const std::chrono::nanoseconds afterSleep = platform::UsedCpuTime();
	CHECK(afterSleep - before < 50ms);

	std::thread([afterSleep]
	{
		while (platform::UsedCpuTime() - afterSleep < 20ms)
			continue;
	}).join();
	CHECK(platform::UsedCpuTime() - afterSleep >= 20ms);
}
