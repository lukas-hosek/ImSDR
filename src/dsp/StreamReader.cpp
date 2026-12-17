// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/StreamReader.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <utility>

namespace dsp
{

constexpr int kMinQueueBlocks = 4;

std::optional<RunEnd> StreamRun::End() const
{
	const int end = _end.load();
	if (end == kIsRunning)
		return std::nullopt;
	return static_cast<RunEnd>(end);
}

StreamQueue::StreamQueue(base::Ref<StreamRun> run, BlockPool& pool, int capacityBlocks)
	: _run(std::move(run)), _reservation(pool.Reserve(capacityBlocks + kBlocksHeldOutsideQueue)), _blocks(capacityBlocks)
{
}

std::optional<RunEnd> StreamQueue::End() const
{
	if (_isDisconnected.load(std::memory_order_acquire))
		return RunEnd::Stopped;
	return _run->End();
}

StreamReader::StreamReader(std::chrono::milliseconds queueDepth) : _queueDepth(queueDepth)
{
}

StreamItem StreamReader::Read()
{
	for (;;)
	{
		const uint32_t signal = _signal.load(std::memory_order_acquire);
		StreamItem item = TryRead();
		if (item.kind != StreamItem::Kind::Nothing || _isWakeRequested.exchange(false, std::memory_order_acquire))
			return item;
		_signal.wait(signal, std::memory_order_acquire);
	}
}

StreamItem StreamReader::TryRead()
{
	_finishedQueue = nullptr;
	while (!_queue)
	{
		if (!_hasPending.load(std::memory_order_acquire))
			return {};
		TakeNextRun();
		const bool wasAwaitingRestart = std::exchange(_isAwaitingRestart, false);
		if (_queue)
			return {.kind = StreamItem::Kind::Started, .stream = _queue->Run().Info()};
		if (wasAwaitingRestart)
			return {.kind = StreamItem::Kind::Ended, .end = RunEnd::Stopped};
	}

	// Looked up before the queue: blocks published before the end must not be missed
	const std::optional<RunEnd> end = _queue->End();
	if (std::optional<BlockRef> block = _queue->TryPop())
	{
		_poppedBlocks.fetch_add(1, std::memory_order_relaxed);
		return {.kind = StreamItem::Kind::Block, .block = std::move(*block)};
	}
	if (!end)
		return {};
	_finishedQueue = std::exchange(_queue, nullptr);
	_isAwaitingRestart = *end == RunEnd::Restarting;
	return {.kind = StreamItem::Kind::Ended, .end = *end};
}

void StreamReader::TakeNextRun()
{
	const std::scoped_lock lock(_pendingMutex);
	_queue = std::move(_pending.front());
	_pending.pop_front();
	_hasPending.store(!_pending.empty(), std::memory_order_relaxed);
}

void StreamReader::Wake()
{
	_isWakeRequested.store(true, std::memory_order_release);
	Notify();
}

void StreamReader::Notify()
{
	_signal.fetch_add(1, std::memory_order_release);
	_signal.notify_one();
}

QueueHealth StreamReader::Health() const
{
	const int capacity = _capacityBlocks.load(std::memory_order_relaxed);
	// The blocks that are left from older runs aren't in the newest queue, and are read before its first one
	const uint64_t popped = std::max(_poppedBlocks.load(std::memory_order_relaxed),
		_pushedBeforeRun.load(std::memory_order_relaxed));
	// The consumer may take a block before the producer has counted it
	const uint64_t pushed = std::max(_pushedBlocks.load(std::memory_order_relaxed), popped);
	const float queuedBlocks = static_cast<float>(pushed - popped);
	return {
		.fill = capacity == 0 ? 0 : std::min(queuedBlocks / static_cast<float>(capacity), 1.0f),
		.gaps = _gaps.load(std::memory_order_relaxed),
		.lostSeconds = _lostSeconds.load(std::memory_order_relaxed),
		.longestGap = _longestGap.load(std::memory_order_relaxed),
	};
}

base::Ref<StreamQueue> StreamReader::Connect(const base::Ref<StreamRun>& run, BlockPool& pool)
{
	const StreamInfo& stream = run->Info();
	assert(stream.sampleRate > 0 && stream.maxBlockSamples > 0);
	const double depthSeconds = std::chrono::duration<double>(_queueDepth).count();
	const double blocks = std::ceil(depthSeconds * stream.sampleRate / stream.maxBlockSamples);
	const int capacity = std::max(kMinQueueBlocks, static_cast<int>(blocks));
	const auto queue = base::MakeRef<StreamQueue>(run, pool, capacity);

	_capacityBlocks.store(capacity, std::memory_order_relaxed);
	_pushedBeforeRun.store(_pushedBlocks.load(std::memory_order_relaxed), std::memory_order_relaxed);
	_gaps.store(0, std::memory_order_relaxed);
	_lostSeconds.store(0, std::memory_order_relaxed);
	_longestGap.store(0, std::memory_order_relaxed);
	_currentGap = 0;
	{
		const std::scoped_lock lock(_pendingMutex);
		_pending.push_back(queue);
		_hasPending.store(true, std::memory_order_release);
	}
	Notify();
	return queue;
}

void StreamReader::CancelRestart()
{
	{
		const std::scoped_lock lock(_pendingMutex);
		_pending.push_back(nullptr);
		_hasPending.store(true, std::memory_order_release);
	}
	Notify();
}

void StreamReader::Push(StreamQueue& queue, const BlockRef& block)
{
	if (queue.TryPush(BlockRef(block)))
	{
		_pushedBlocks.fetch_add(1, std::memory_order_relaxed);
		_currentGap = 0;
		Notify();
		return;
	}

	if (_currentGap == 0)
		_gaps.fetch_add(1, std::memory_order_relaxed);
	const double seconds = block->SampleCount() / queue.Run().Info().sampleRate;
	_currentGap += seconds;
	_lostSeconds.store(_lostSeconds.load(std::memory_order_relaxed) + seconds, std::memory_order_relaxed);
	_longestGap.store(std::max(_longestGap.load(std::memory_order_relaxed), _currentGap), std::memory_order_relaxed);
}

} // namespace dsp
