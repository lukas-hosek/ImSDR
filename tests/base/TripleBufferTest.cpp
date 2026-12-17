// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/TripleBuffer.hpp"
#include "support/Test.hpp"

#include <array>
#include <string>
#include <thread>

TEST(TripleBufferDeliversTheLatestValue)
{
	base::TripleBuffer<std::string> buffer("initial");
	CHECK(!buffer.Fetch());
	CHECK_EQUAL(buffer.Get(), "initial");

	buffer.Write("first");
	buffer.Write("second");
	CHECK_EQUAL(buffer.Get(), "initial");
	CHECK(buffer.Fetch());
	CHECK_EQUAL(buffer.Get(), "second");
	CHECK(!buffer.Fetch());
	CHECK_EQUAL(buffer.Get(), "second");
}

TEST(TripleBufferNeverShowsHalfWrittenValues)
{
	constexpr int kLastValue = 200'000;
	// Wide enough that a torn write would show
	using Value = std::array<int, 64>;
	base::TripleBuffer<Value> buffer;

	std::jthread writer([&buffer]
	{
		Value value;
		for (int i = 1; i <= kLastValue; ++i)
		{
			value.fill(i);
			buffer.Write(value);
		}
	});

	int previous = 0;
	bool isWhole = true;
	bool isInOrder = true;
	while (previous < kLastValue)
	{
		if (!buffer.Fetch())
			continue;
		const Value& value = buffer.Get();
		for (const int element : value)
			isWhole &= element == value[0];
		isInOrder &= value[0] > previous;
		previous = value[0];
	}
	CHECK(isWhole);
	CHECK(isInOrder);
}
