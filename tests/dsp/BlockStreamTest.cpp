// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockStream.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using dsp::BlockStream;
using dsp::RunEnd;
using dsp::StreamItem;
using dsp::StreamReader;
using Kind = dsp::StreamItem::Kind;

constexpr int kBlockSamples = 64;
constexpr double kSampleRate = 64'000; // one block per millisecond
constexpr dsp::StreamInfo kStream = {.sampleRate = kSampleRate, .maxBlockSamples = kBlockSamples};
constexpr size_t kBlockBytes = kBlockSamples * sizeof(std::complex<float>);

// Produces runs of numbered samples, as a source does
class TestProducer final
{
public:
	BlockStream& Stream() { return _stream; }

	void Begin()
	{
		_pools.push_back(std::make_unique<dsp::BlockPool>(kBlockBytes));
		_reservation.emplace(_pools.back()->Reserve(1));
		_stream.BeginRun(kStream, *_pools.back());
		_sampleCount = 0;
	}

	bool Publish()
	{
		const base::Ref<dsp::Block> block = _pools.back()->TryAcquire();
		if (!block)
			return false;
		block->Prepare({.firstSample = _sampleCount}, dsp::SampleFormat::Cf32, kBlockSamples);
		std::ranges::fill(block->WritableSamples(), Content(_sampleCount));
		_stream.Publish(block);
		_sampleCount += kBlockSamples;
		return true;
	}

	void Release()
	{
		_stream.ReleaseRun();
		_reservation.reset();
	}

	uint64_t SampleCount() const { return _sampleCount; }
	bool IsIdle() const { return std::ranges::all_of(_pools, [](const auto& pool) { return pool->IsIdle(); }); }

	static std::complex<float> Content(uint64_t firstSample) { return static_cast<float>(firstSample % 100'003); }

private:
	std::vector<std::unique_ptr<dsp::BlockPool>> _pools; // first, because it has to outlive everything that uses blocks
	BlockStream _stream;
	std::optional<dsp::BlockPool::Reservation> _reservation;
	uint64_t _sampleCount = 0;
};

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
