// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/Snapshot.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

TEST(SnapshotIsNeverReadAfterItsReplacement)
{
	using Values = std::vector<int>;
	base::Snapshot<Values> snapshot(std::make_unique<const Values>(50, 0));
	std::atomic<bool> isDone = false;
	bool isWhole = true;
	bool isInOrder = true;

	std::jthread reader([&]
	{
		int previous = 0;
		while (!isDone)
		{
			snapshot.Read([&](const Values& values)
			{
				isWhole &= std::ranges::count(values, values[0]) == 50;
				isInOrder &= values[0] >= previous;
				previous = values[0];
			});
		}
	});
	// Under AddressSanitizer or ThreadSanitizer, a replaced value that is still being read would be reported
	for (int i = 1; i <= 20'000; ++i)
		snapshot.Replace(std::make_unique<const Values>(50, i));
	isDone = true;
	reader.join();

	CHECK(isWhole);
	CHECK(isInOrder);
	CHECK_EQUAL(snapshot.Get()[0], 20'000);
}
