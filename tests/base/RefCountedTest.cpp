// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/RefCounted.hpp"
#include "support/Test.hpp"

#include <thread>
#include <vector>

class CountingObject : public base::RefCounted
{
public:
	explicit CountingObject(std::atomic<int>& aliveCount) : _aliveCount(aliveCount) { ++_aliveCount; }

protected:
	~CountingObject() override { --_aliveCount; }

private:
	std::atomic<int>& _aliveCount;
};

class DerivedObject final : public CountingObject
{
public:
	using CountingObject::CountingObject;
};

TEST(LastReferenceDestroysTheObject)
{
	std::atomic<int> aliveCount = 0;
	{
		base::Ref<CountingObject> first = base::MakeRef<CountingObject>(aliveCount);
		base::Ref<CountingObject> second = first;
		CHECK(first == second);
		first = nullptr;
		CHECK(!first);
		CHECK_EQUAL(aliveCount.load(), 1);
		const base::Ref<CountingObject>& sameReference = second;
		second = sameReference;
		CHECK(second);
	}
	CHECK_EQUAL(aliveCount.load(), 0);
}

TEST(ReferencesConvertToBaseAndConst)
{
	std::atomic<int> aliveCount = 0;
	const base::Ref<DerivedObject> derived = base::MakeRef<DerivedObject>(aliveCount);
	const base::Ref<const CountingObject> constBase = derived;
	CHECK(constBase.Get() == derived.Get());
	static_assert(!std::is_constructible_v<base::Ref<DerivedObject>, base::Ref<const CountingObject>>);
}

TEST(ThreadsShareReferences)
{
	std::atomic<int> aliveCount = 0;
	base::Ref<CountingObject> shared = base::MakeRef<CountingObject>(aliveCount);
	{
		std::vector<std::jthread> threads;
		for (int i = 0; i < 4; ++i)
			threads.emplace_back([reference = shared]
			{
				for (int n = 0; n < 20'000; ++n)
					const base::Ref<CountingObject> copy = reference;
			});
		shared = nullptr;
	}
	CHECK_EQUAL(aliveCount.load(), 0);
}
