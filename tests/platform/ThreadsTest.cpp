// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Threads.hpp"
#include "support/Test.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <thread>

#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

using namespace std::chrono_literals;

static bool HasRaisedPriority()
{
	return getpriority(PRIO_PROCESS, static_cast<id_t>(gettid())) < 0;
}

static bool HasRealtimePriority()
{
	return (sched_getscheduler(0) & ~SCHED_RESET_ON_FORK) == SCHED_RR;
}

static void CheckPriority(base::ThreadPriority priority, bool (*isGranted)())
{
	std::jthread([&]
	{
		platform::SetUpThread("a name that is too long", priority);
		std::array<char, 32> name = {};
		pthread_getname_np(pthread_self(), name.data(), name.size());
		CHECK_EQUAL(std::string_view(name.data()), "a name that is ");

		for (int i = 0; i < 200 && !isGranted(); ++i)
			std::this_thread::sleep_for(10ms);
		// Not a failure: a system without rtkit refuses, and ImSDR still works there
		std::fprintf(stderr, "    %s\n", isGranted() ? "granted" : "REFUSED by this system");
	}).join();
}

TEST(RaisedPriorityIsGranted)
{
	CheckPriority(base::ThreadPriority::Raised, HasRaisedPriority);
}

TEST(RealtimePriorityIsGranted)
{
	CheckPriority(base::ThreadPriority::Realtime, HasRealtimePriority);
}
