// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/CacheLine.hpp"
#include "base/RefCounted.hpp"
#include "base/SpscQueue.hpp"
#include "dsp/Block.hpp"
#include "dsp/BlockPool.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>

namespace dsp
{

// Fixed for a whole run: from one start of the source to its end
struct StreamInfo
{
	SampleFormat format = SampleFormat::Cf32;
	double sampleRate = 0; // Hz
	int maxBlockSamples = 0; // no block of the run is longer
	int decimation = 1;
	float effectiveBits = 8;
};

enum class RunEnd
{
	Stopped, // the source stopped, failed or was disconnected
	Restarting // only something changes that can't during a run, such as the sample rate: another run follows
};

// What a consumer reads, in this order for every run: Started, any number of Blocks, Ended.
// If the run that should follow Ended with Restarting can't start, a second Ended says Stopped.
// A consumer may hold two blocks at once, and has to let go of those of a finished run before it reads on.
struct StreamItem
{
	enum class Kind
	{
		Nothing,
		Started,
		Block,
		Ended
	};

	Kind kind = Kind::Nothing;
	StreamInfo stream; // Started
	BlockRef block; // Block
	RunEnd end = RunEnd::Stopped; // Ended
};

// Counts only what was lost because this queue was full
struct QueueHealth
{
	float fill = 0; // 0 to 1
	uint32_t gaps = 0; // since the run started
	double lostSeconds = 0; // in all gaps together
	double longestGap = 0; // seconds

	// Of something with two queues, such as a radio's input and its recording: the fuller one, and the gaps of both
	QueueHealth CombinedWith(const QueueHealth& other) const
	{
		return {
			.fill = fill > other.fill ? fill : other.fill,
			.gaps = gaps + other.gaps,
			.lostSeconds = lostSeconds + other.lostSeconds,
			.longestGap = longestGap > other.longestGap ? longestGap : other.longestGap,
		};
	}
};

// What all the queues of one run have in common. The end is a flag, so that a full queue can't lose it.
class StreamRun final : public base::RefCounted
{
public:
	explicit StreamRun(const StreamInfo& stream) : _stream(stream) {}

	const StreamInfo& Info() const { return _stream; }
	void SetEnd(RunEnd end) { _end.store(static_cast<int>(end)); }
	std::optional<RunEnd> End() const;

private:
	static constexpr int kIsRunning = -1;

	const StreamInfo _stream;
	std::atomic<int> _end = kIsRunning;
};

// The blocks of one run on their way to one consumer
class StreamQueue final : public base::RefCounted
{
public:
	StreamQueue(base::Ref<StreamRun> run, BlockPool& pool, int capacityBlocks);

	const StreamRun& Run() const { return *_run; }
	bool TryPush(BlockRef block) { return _blocks.TryPush(std::move(block)); }
	std::optional<BlockRef> TryPop() { return _blocks.TryPop(); }

	// The consumer was removed from the stream, so for this queue the run is over
	void Disconnect() { _isDisconnected.store(true, std::memory_order_release); }
	std::optional<RunEnd> End() const;

private:
	// A consumer may hold a block that it works on and one that it has just read
	static constexpr int kBlocksHeldOutsideQueue = 2;

	base::Ref<StreamRun> _run;
	BlockPool::Reservation _reservation; // above _blocks: they have to be back in the pool first
	base::SpscQueue<BlockRef> _blocks;
	std::atomic<bool> _isDisconnected = false;
};

// A consumer's connection to one stream. It lasts over many runs, and has a new queue for each.
class StreamReader final : public base::RefCounted
{
public:
	explicit StreamReader(std::chrono::milliseconds queueDepth); // but always at least four blocks

	StreamItem Read(); // consumer's thread: waits; Nothing after Wake()
	StreamItem TryRead(); // consumer's thread: never waits; Nothing if there is nothing to read
	void Wake(); // any thread
	QueueHealth Health() const; // any thread

private:
	friend class BlockStream;

	// Main thread, before the producer knows the queue
	base::Ref<StreamQueue> Connect(const base::Ref<StreamRun>& run, BlockPool& pool);
	// Main thread: if the last run ended with Restarting, the consumer gets another end, with Stopped
	void CancelRestart();

	// Producer's thread
	void Push(StreamQueue& queue, const BlockRef& block);
	void Notify(); // any thread: there is something new to read

	void TakeNextRun();

	const std::chrono::milliseconds _queueDepth;

	// Runs that the consumer hasn't reached yet. Empty stands for "the restart was cancelled".
	// The lock is only taken between two runs, never while blocks flow.
	std::mutex _pendingMutex;
	std::deque<base::Ref<StreamQueue>> _pending;
	std::atomic<bool> _hasPending = false;

	// Consumer's thread only
	base::Ref<StreamQueue> _queue; // the run that it reads now
	base::Ref<StreamQueue> _finishedQueue; // until the next call, because its reservation covers blocks still held
	bool _isAwaitingRestart = false;

	// Changes with everything new, for Read() to wait on
	alignas(base::kCacheLineSize) std::atomic<uint32_t> _signal = 0;
	std::atomic<bool> _isWakeRequested = false;

	std::atomic<uint64_t> _poppedBlocks = 0; // of all runs

	// Written by the producer's thread, or by the main thread between two runs
	alignas(base::kCacheLineSize) std::atomic<uint64_t> _pushedBlocks = 0; // of all runs
	std::atomic<uint64_t> _pushedBeforeRun = 0;
	std::atomic<int> _capacityBlocks = 0;
	std::atomic<uint32_t> _gaps = 0;
	std::atomic<double> _lostSeconds = 0;
	std::atomic<double> _longestGap = 0;
	double _currentGap = 0; // seconds, producer's thread only
};

} // namespace dsp
