// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/SpscQueue.hpp"
#include "support/Test.hpp"

#include <cstdint>
#include <memory>
#include <thread>

TEST(QueueKeepsTheOrderAndItsCapacity)
{
	base::SpscQueue<int> queue(3);
	CHECK(!queue.TryPop());
	for (int round = 0; round < 10; ++round)
	{
		CHECK(queue.TryPush(1));
		CHECK(queue.TryPush(2));
		CHECK(queue.TryPush(3));
		CHECK(!queue.TryPush(4));
		CHECK_EQUAL(queue.Size(), 3u);
		CHECK(queue.TryPop() == 1);
		CHECK(queue.TryPop() == 2);
		CHECK(queue.TryPop() == 3);
		CHECK(!queue.TryPop());
	}
}

TEST(QueueGivesUpWhatItHeld)
{
	base::SpscQueue<std::shared_ptr<int>> queue(2);
	const auto item = std::make_shared<int>(1);
	queue.TryPush(std::shared_ptr(item));
	CHECK(queue.TryPop().value() == item);
	CHECK_EQUAL(item.use_count(), 1);

	queue.TryPush(std::shared_ptr(item));
	queue.TryPush(std::shared_ptr(item));
	auto rejected = item;
	CHECK(!queue.TryPush(std::move(rejected)));
	CHECK(rejected == item);
}

TEST(QueueLosesNothingBetweenThreads)
{
	constexpr uint64_t kItemCount = 300'000;
	base::SpscQueue<std::unique_ptr<uint64_t>> queue(16);

	std::jthread producer([&queue]
	{
		for (uint64_t i = 0; i < kItemCount; ++i)
		{
			auto item = std::make_unique<uint64_t>(i);
			while (!queue.TryPush(std::move(item)))
				std::this_thread::yield();
		}
	});

	bool isInOrder = true;
	for (uint64_t expected = 0; expected < kItemCount;)
	{
		CHECK(queue.Size() <= queue.Capacity());
		if (const auto item = queue.TryPop())
			isInOrder &= **item == expected++;
		else
			std::this_thread::yield();
	}
	CHECK(isInOrder);
	CHECK_EQUAL(queue.Size(), 0u);
}
