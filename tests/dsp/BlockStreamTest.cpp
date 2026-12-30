// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockStream.hpp"
#include "support/Test.hpp"
#include "support/TestProducer.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

using namespace std::chrono_literals;
using dsp::BlockStream;
using dsp::RunEnd;
using dsp::StreamItem;
using dsp::StreamReader;
using Kind = dsp::StreamItem::Kind;
using test::kBlockSamples;
using test::kSampleRate;
using test::TestProducer;

TEST(ReaderGetsStartBlocksAndEnd)
{
	TestProducer producer;
	BlockStream& stream = producer.Stream();
	const auto reader = base::MakeRef<StreamReader>(10ms);
	stream.Add(reader);
	CHECK(reader->TryRead().kind == Kind::Nothing);

	producer.Begin();
	const StreamItem started = reader->Read();
	CHECK(started.kind == Kind::Started);
	CHECK_EQUAL(started.stream.sampleRate, kSampleRate);
	CHECK(reader->TryRead().kind == Kind::Nothing);
	for (int i = 0; i < 3; ++i)
		CHECK(producer.Publish());
	stream.EndRun(RunEnd::Restarting);
	producer.Release();
	for (uint64_t i = 0; i < 3; ++i)
	{
		const StreamItem item = reader->Read();
		CHECK(item.kind == Kind::Block);
		CHECK_EQUAL(item.block->Info().firstSample, i * kBlockSamples);
	}
	CHECK(!producer.IsIdle());
	const StreamItem ended = reader->Read();
	CHECK(ended.kind == Kind::Ended);
	CHECK(ended.end == RunEnd::Restarting);
	CHECK(reader->TryRead().kind == Kind::Nothing);
	CHECK(producer.IsIdle());
}

TEST(FullQueueLosesOnlyItsOwnBlocks)
{
	TestProducer producer;
	BlockStream& stream = producer.Stream();
	const auto stuck = base::MakeRef<StreamReader>(10ms);
	const auto quick = base::MakeRef<StreamReader>(10ms);
	stream.Add(stuck);
	stream.Add(quick);
	producer.Begin();
	CHECK(quick->Read().kind == Kind::Started);
	for (int i = 0; i < 30; ++i)
	{
		CHECK(producer.Publish());
		CHECK(quick->TryRead().kind == Kind::Block);
	}
	CHECK_EQUAL(quick->Health().gaps, 0u);
	CHECK_EQUAL(quick->Health().fill, 0.0f);
	CHECK_EQUAL(stuck->Health().gaps, 1u);
	CHECK_EQUAL(stuck->Health().fill, 1.0f);
	CHECK_NEAR(stuck->Health().lostSeconds, 0.020, 1e-9);
	CHECK_NEAR(stuck->Health().longestGap, 0.020, 1e-9);

	// Room for two, then the next one is lost again
	CHECK(stuck->Read().kind == Kind::Started);
	stuck->Read();
	stuck->Read();
	for (int i = 0; i < 3; ++i)
		producer.Publish();
	CHECK_EQUAL(stuck->Health().gaps, 2u);
	CHECK_NEAR(stuck->Health().lostSeconds, 0.021, 1e-9);
	CHECK_NEAR(stuck->Health().longestGap, 0.020, 1e-9);

	stream.EndRun(RunEnd::Stopped);
	int blockCount = 0;
	StreamItem item = stuck->Read();
	for (; item.kind == Kind::Block; item = stuck->Read())
		++blockCount;
	CHECK_EQUAL(blockCount, 10);
	CHECK(item.kind == Kind::Ended);

	producer.Begin();
	CHECK_EQUAL(stuck->Health().gaps, 0u);
	CHECK_EQUAL(stuck->Health().lostSeconds, 0.0);
	CHECK_EQUAL(stuck->Health().longestGap, 0.0);
}

TEST(RemovedReaderKeepsItsBlocks)
{
	TestProducer producer;
	BlockStream& stream = producer.Stream();
	const auto reader = base::MakeRef<StreamReader>(10ms);
	producer.Begin();
	stream.Add(reader);
	producer.Publish();
	stream.Remove(*reader);
	producer.Publish();
	CHECK(reader->Read().kind == Kind::Started);
	CHECK_EQUAL(reader->Read().block->Info().firstSample, 0u);
	const StreamItem ended = reader->Read();
	CHECK(ended.kind == Kind::Ended);
	CHECK(ended.end == RunEnd::Stopped);
	CHECK(reader->TryRead().kind == Kind::Nothing);
	stream.EndRun(RunEnd::Stopped);
	CHECK(reader->TryRead().kind == Kind::Nothing);
}

// It would only get the last moment of the run
TEST(ReaderThatComesAfterTheAnnouncedEndWaitsForTheNextRun)
{
	TestProducer producer;
	BlockStream& stream = producer.Stream();
	const auto early = base::MakeRef<StreamReader>(10ms);
	const auto late = base::MakeRef<StreamReader>(10ms);
	stream.Add(early);
	CHECK(!stream.IsRunning());
	producer.Begin();
	CHECK(stream.IsRunning());
	stream.AnnounceEnd();
	CHECK(!stream.IsRunning());
	stream.Add(late);
	CHECK(producer.Publish());
	stream.EndRun(RunEnd::Restarting);
	producer.Release();
	CHECK(early->Read().kind == Kind::Started);
	CHECK(early->Read().kind == Kind::Block);
	CHECK(early->Read().end == RunEnd::Restarting);
	CHECK(late->TryRead().kind == Kind::Nothing);

	producer.Begin();
	const auto third = base::MakeRef<StreamReader>(10ms);
	stream.Add(third);
	CHECK(producer.Publish());
	stream.EndRun(RunEnd::Stopped);
	producer.Release();
	for (StreamReader* const reader : {early.Get(), late.Get(), third.Get()})
	{
		CHECK(reader->Read().kind == Kind::Started);
		CHECK(reader->Read().kind == Kind::Block);
		CHECK(reader->Read().end == RunEnd::Stopped);
	}
}

TEST(EveryRunHasANumberOfItsOwn)
{
	TestProducer first;
	TestProducer second;
	CHECK_EQUAL(first.Stream().RunId(), 0u);
	first.Begin();
	const uint32_t firstRun = first.Stream().RunId();
	CHECK(firstRun != 0);
	first.Stream().EndRun(RunEnd::Stopped);
	first.Release();
	CHECK_EQUAL(first.Stream().RunId(), firstRun);
	second.Begin();
	const uint32_t secondRun = second.Stream().RunId();
	CHECK(secondRun != firstRun);
	second.Stream().EndRun(RunEnd::Stopped);
	second.Release();
	first.Begin();
	CHECK(first.Stream().RunId() != firstRun);
	CHECK(first.Stream().RunId() != secondRun);
	first.Stream().EndRun(RunEnd::Stopped);
	first.Release();
}

TEST(CancelledRestartEndsOnceMore)
{
	TestProducer producer;
	BlockStream& stream = producer.Stream();
	const auto waiting = base::MakeRef<StreamReader>(10ms);
	const auto removed = base::MakeRef<StreamReader>(10ms);
	const auto late = base::MakeRef<StreamReader>(10ms);
	stream.Add(waiting);
	stream.Add(removed);
	producer.Begin();
	stream.EndRun(RunEnd::Restarting);
	producer.Release();
	stream.Add(late);
	stream.Remove(*removed);
	stream.CancelRestart();
	stream.CancelRestart();
	for (StreamReader* const reader : {waiting.Get(), removed.Get()})
	{
		CHECK(reader->Read().kind == Kind::Started);
		CHECK(reader->Read().end == RunEnd::Restarting);
		const StreamItem item = reader->Read();
		CHECK(item.kind == Kind::Ended);
		CHECK(item.end == RunEnd::Stopped);
		CHECK(reader->TryRead().kind == Kind::Nothing);
	}
	// It never saw a run
	CHECK(late->TryRead().kind == Kind::Nothing);
}

// Nothing wakes the reader but the events themselves
TEST(EveryEventWakesASleepingReader)
{
	TestProducer producer;
	BlockStream& stream = producer.Stream();
	const auto reader = base::MakeRef<StreamReader>(10ms);
	stream.Add(reader);

	std::atomic<int> readCount = 0;
	std::atomic<Kind> lastKind = Kind::Nothing;
	std::jthread consumer([&]
	{
		for (int i = 0; i < 4; ++i)
		{
			lastKind = reader->Read().kind;
			++readCount;
		}
	});
	const auto checkNextEvent = [&](int number, Kind kind)
	{
		for (int i = 0; i < 2000 && readCount < number; ++i)
			std::this_thread::sleep_for(1ms);
		CHECK_EQUAL(readCount.load(), number);
		CHECK(lastKind == kind);
		std::this_thread::sleep_for(5ms); // until it sleeps again
	};
	producer.Begin();
	checkNextEvent(1, Kind::Started);
	producer.Publish();
	checkNextEvent(2, Kind::Block);
	stream.EndRun(RunEnd::Restarting);
	checkNextEvent(3, Kind::Ended);
	stream.CancelRestart();
	checkNextEvent(4, Kind::Ended);
	for (int i = 0; i < 4; ++i)
		reader->Wake(); // only for the case that an event is missing
}

// Every block comes just when the reader is about to fall asleep
TEST(NoBlockIsForgottenWhileTheReaderFallsAsleep)
{
	constexpr int kBlockCount = 50'000;
	TestProducer producer;
	const auto reader = base::MakeRef<StreamReader>(10ms);
	producer.Stream().Add(reader);
	std::atomic<int> blockCount = 0;
	std::atomic<bool> isStopping = false;
	std::jthread consumer([&]
	{
		while (!isStopping)
			blockCount += reader->Read().kind == Kind::Block ? 1 : 0;
	});
	producer.Begin();
	for (int i = 1; i <= kBlockCount; ++i)
	{
		producer.Publish();
		const auto deadline = std::chrono::steady_clock::now() + 2s;
		while (blockCount < i && std::chrono::steady_clock::now() < deadline)
			std::this_thread::yield();
		if (blockCount < i)
			break;
	}
	CHECK_EQUAL(blockCount.load(), kBlockCount);
	isStopping = true;
	reader->Wake();
}

// The reader must not take the end for real while there is still a block before it
TEST(NoBlockIsForgottenBeforeTheEnd)
{
	constexpr int kRunCount = 20'000;
	dsp::BlockPool pool(kBlockSamples * sizeof(std::complex<float>)); // first, because the reader keeps the last run
	TestProducer producer;
	const auto reader = base::MakeRef<StreamReader>(1ms);
	producer.Stream().Add(reader);
	std::atomic<int> endCount = 0;
	int blockCount = 0;
	std::jthread consumer([&]
	{
		while (endCount < kRunCount)
		{
			const StreamItem item = reader->TryRead();
			blockCount += item.kind == Kind::Block ? 1 : 0;
			endCount += item.kind == Kind::Ended ? 1 : 0;
		}
	});
	const dsp::StreamInfo info = {.sampleRate = kSampleRate, .maxBlockSamples = kBlockSamples};
	const dsp::BlockPool::Reservation reservation = pool.Reserve(1);
	for (int run = 1; run <= kRunCount; ++run)
	{
		producer.Stream().BeginRun(info, pool);
		{
			const base::Ref<dsp::Block> block = pool.TryAcquire();
			block->Prepare({}, dsp::SampleFormat::Cf32, kBlockSamples);
			producer.Stream().Publish(block);
		}
		producer.Stream().EndRun(RunEnd::Stopped);
		while (endCount < run)
			std::this_thread::yield();
		producer.Stream().ReleaseRun();
	}
	consumer.join();
	CHECK_EQUAL(blockCount, kRunCount);
}

TEST(ReaderThatJoinsWhileTheRunEndsGetsTheEnd)
{
	for (int round = 0; round < 300; ++round)
	{
		TestProducer producer;
		producer.Begin();
		const auto reader = base::MakeRef<StreamReader>(10ms);
		std::atomic<bool> isStarted = false;
		std::atomic<bool> isEnded = false;
		std::jthread consumer([&]
		{
			isStarted = reader->Read().kind == Kind::Started;
			isEnded = isStarted && reader->Read().kind == Kind::Ended;
		});
		std::jthread ending([&producer] { producer.Stream().EndRun(RunEnd::Stopped); });
		producer.Stream().Add(reader);
		ending.join();
		// If it joined too late, there is no run for it
		std::this_thread::sleep_for(1ms);
		const bool hasJoined = isStarted;
		for (int i = 0; i < 2000 && hasJoined && !isEnded; ++i)
			std::this_thread::sleep_for(1ms);
		CHECK(isEnded || !hasJoined);
		reader->Wake();
	}
}

TEST(BlocksHeldAfterTheEndDontTakeThoseOfOthers)
{
	TestProducer producer;
	BlockStream& stream = producer.Stream();
	const auto leaving = base::MakeRef<StreamReader>(10ms);
	stream.Add(leaving);
	producer.Begin();
	producer.Publish();
	producer.Publish();
	CHECK(leaving->Read().kind == Kind::Started);
	StreamItem first = leaving->Read();
	StreamItem second = leaving->Read();
	stream.Remove(*leaving);
	CHECK(leaving->Read().kind == Kind::Ended);

	// Now with a full queue and two blocks in hand
	const auto stuck = base::MakeRef<StreamReader>(10ms);
	stream.Add(stuck);
	CHECK(stuck->Read().kind == Kind::Started);
	for (int i = 0; i < 2; ++i)
		CHECK(producer.Publish());
	const StreamItem third = stuck->Read();
	const StreamItem fourth = stuck->Read();
	for (int i = 0; i < 20; ++i)
		CHECK(producer.Publish());
	CHECK(first.block && second.block && third.block && fourth.block);
}

TEST(FillLevelIsThatOfTheNewestRun)
{
	TestProducer producer;
	BlockStream& stream = producer.Stream();
	const auto reader = base::MakeRef<StreamReader>(100ms);
	stream.Add(reader);
	producer.Begin();
	for (int i = 0; i < 50; ++i)
		producer.Publish();
	CHECK_NEAR(reader->Health().fill, 0.5, 1e-6);
	stream.EndRun(RunEnd::Restarting);
	producer.Begin({.sampleRate = kSampleRate / 10, .maxBlockSamples = kBlockSamples});
	CHECK_EQUAL(reader->Health().fill, 0.0f);
	producer.Publish();
	CHECK_NEAR(reader->Health().fill, 0.1, 1e-6);
	// The start, the blocks and the end of the old run, and then the new one's start
	for (int i = 0; i < 53; ++i)
		reader->Read();
	CHECK_NEAR(reader->Health().fill, 0.1, 1e-6);
	CHECK(reader->Read().kind == Kind::Block);
	CHECK_EQUAL(reader->Health().fill, 0.0f);
}

TEST(WakeInterruptsWaiting)
{
	const auto reader = base::MakeRef<StreamReader>(10ms);
	std::jthread other([&reader]
	{
		std::this_thread::sleep_for(5ms);
		reader->Wake();
	});
	CHECK(reader->Read().kind == Kind::Nothing);
}

// Checks everything that a consumer can rely on, while it reads on a thread of its own
class TestConsumer final
{
public:
	TestConsumer(std::chrono::milliseconds queueDepth, std::chrono::microseconds workPerBlock)
		: _reader(base::MakeRef<StreamReader>(queueDepth)), _workPerBlock(workPerBlock), _thread([this] { Run(); })
	{
	}

	~TestConsumer() { Stop(); }

	// Reads everything that is left first
	void Stop()
	{
		_isStopping = true;
		_reader->Wake();
		if (_thread.joinable())
			_thread.join();
	}

	const base::Ref<StreamReader>& Reader() const { return _reader; }

	// Valid after Stop()
	int runCount = 0;
	int endCount = 0;
	uint64_t receivedSamples = 0;
	uint64_t missedSamples = 0; // between two blocks, so not those at the end of a run
	bool isConsistent = true;

private:
	void Run()
	{
		for (;;)
		{
			// Looked up first, so that nothing that arrived before the request is left behind
			const bool isStopping = _isStopping;
			const StreamItem item = isStopping ? _reader->TryRead() : _reader->Read();
			if (item.kind == Kind::Nothing && isStopping)
				return;
			Check(item);
		}
	}

	void Check(const StreamItem& item)
	{
		switch (item.kind)
		{
		case Kind::Started:
			isConsistent &= !_isRunGoing;
			_isRunGoing = true;
			_isFirstBlock = true;
			++runCount;
			break;
		case Kind::Block:
			isConsistent &= _isRunGoing;
			CheckBlock(*item.block);
			break;
		case Kind::Ended:
			if (_isRunGoing)
				++endCount;
			else // Only to say that the restart didn't come
				isConsistent &= _isAwaitingRestart && item.end == RunEnd::Stopped;
			_isRunGoing = false;
			_isAwaitingRestart = item.end == RunEnd::Restarting;
			break;
		case Kind::Nothing: break;
		}
	}

	void CheckBlock(const dsp::Block& block)
	{
		const uint64_t firstSample = block.Info().firstSample;
		if (!_isFirstBlock)
		{
			isConsistent &= firstSample >= _nextSample;
			missedSamples += firstSample - _nextSample;
		}
		_isFirstBlock = false;
		_nextSample = firstSample + block.SampleCount();
		receivedSamples += block.SampleCount();
		if (_workPerBlock > 0us)
			std::this_thread::sleep_for(_workPerBlock);
		// After the work: a block that went back to the pool too early would have new content by now
		const std::complex<float> expected = TestProducer::Content(firstSample);
		isConsistent &= std::ranges::all_of(block.Samples(), [expected](auto sample) { return sample == expected; });
	}

	base::Ref<StreamReader> _reader;
	std::chrono::microseconds _workPerBlock;
	std::atomic<bool> _isStopping = false;
	bool _isRunGoing = false;
	bool _isAwaitingRestart = false;
	bool _isFirstBlock = true;
	uint64_t _nextSample = 0;
	std::jthread _thread;
};

TEST(StressWithSlowStuckAndChangingConsumers)
{
	constexpr int kRunCount = 30;
	constexpr int kBlocksPerRun = 10'000;
	constexpr auto kQueueDepth = 250ms;

	TestProducer producer;
	BlockStream& stream = producer.Stream();
	TestConsumer quick(kQueueDepth, 0us);
	TestConsumer slow(kQueueDepth, 100us);
	const auto stuck = base::MakeRef<StreamReader>(kQueueDepth);
	stream.Add(quick.Reader());
	stream.Add(slow.Reader());
	stream.Add(stuck);

	uint64_t producedSamples = 0;
	bool hadBlockForProducer = true;
	for (int run = 0; run < kRunCount; ++run)
	{
		producer.Begin();
		std::atomic<bool> isProducing = true;
		std::jthread producerThread([&]
		{
			for (int i = 0; i < kBlocksPerRun; ++i)
			{
				// Only as fast as the quick consumer can read, whatever else runs on this machine: any loss is a fault
				while (quick.Reader()->Health().fill > 0.5f)
					std::this_thread::yield();
				hadBlockForProducer &= producer.Publish();
			}
			stream.EndRun(run + 1 < kRunCount ? RunEnd::Restarting : RunEnd::Stopped);
			isProducing = false;
		});
		// Consumers that come and go while blocks flow. Some leave blocks in their queue.
		while (isProducing)
		{
			TestConsumer visitor(5ms, 0us);
			const auto silent = base::MakeRef<StreamReader>(5ms);
			stream.Add(visitor.Reader());
			stream.Add(silent);
			std::this_thread::sleep_for(50us);
			stream.Remove(*visitor.Reader());
			stream.Remove(*silent);
			visitor.Stop();
			CHECK(visitor.isConsistent);
			CHECK_EQUAL(visitor.runCount, visitor.endCount);
		}
		producerThread.join();
		producer.Release();
		producedSamples += producer.SampleCount();
	}

	quick.Stop();
	slow.Stop();
	CHECK(hadBlockForProducer);
	CHECK(quick.isConsistent);
	CHECK_EQUAL(quick.runCount, kRunCount);
	CHECK_EQUAL(quick.endCount, kRunCount);
	CHECK_EQUAL(quick.receivedSamples, producedSamples);
	CHECK_EQUAL(quick.missedSamples, 0u);

	CHECK(slow.isConsistent);
	CHECK_EQUAL(slow.runCount, kRunCount);
	CHECK_EQUAL(slow.endCount, kRunCount);
	CHECK(slow.receivedSamples < producedSamples);
	CHECK(slow.missedSamples > 0);
	CHECK(slow.receivedSamples + slow.missedSamples <= producedSamples);

	// The stuck one still has its blocks of every run, and gets them in order when it recovers
	CHECK(!producer.IsIdle());
	int runCount = 0;
	int blockCount = 0;
	for (StreamItem item = stuck->TryRead(); item.kind != Kind::Nothing; item = stuck->TryRead())
	{
		runCount += item.kind == Kind::Started ? 1 : 0;
		blockCount += item.kind == Kind::Block ? 1 : 0;
	}
	CHECK_EQUAL(runCount, kRunCount);
	CHECK_EQUAL(blockCount, kRunCount * 250);
	CHECK(producer.IsIdle());
}

// A module with two queues, such as its input and its disk, reports them as one
TEST(CombinedHealthHasTheWorseFillAndAllGaps)
{
	const dsp::QueueHealth input{.fill = 0.25f, .gaps = 2, .lostSeconds = 0.5, .longestGap = 0.375};
	const dsp::QueueHealth disk{.fill = 0.75f, .gaps = 1, .lostSeconds = 0.25, .longestGap = 0.25};
	for (const dsp::QueueHealth& both : {input.CombinedWith(disk), disk.CombinedWith(input)})
	{
		CHECK_EQUAL(both.fill, 0.75f);
		CHECK_EQUAL(both.gaps, 3u);
		CHECK_EQUAL(both.lostSeconds, 0.75);
		CHECK_EQUAL(both.longestGap, 0.375);
	}
}
