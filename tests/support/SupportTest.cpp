// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/Test.hpp"

#include <atomic>
#include <thread>

// Shows that a test program runs, with threads, under each sanitizer
TEST(ChecksPassOnTwoThreads)
{
	std::atomic<int> count = 0;
	{
		std::jthread other([&count] { ++count; });
		++count;
	}
	CHECK(count == 2);
	CHECK_EQUAL(count.load(), 2);
	CHECK_NEAR(0.1 + 0.2, 0.3, 1e-12);
}
