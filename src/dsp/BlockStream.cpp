// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockStream.hpp"

#include <algorithm>
#include <cassert>

namespace dsp
{

void BlockStream::Add(base::Ref<StreamReader> reader)
{
	auto next = std::make_unique<State>(_state.Get());
	base::Ref<StreamQueue> queue;
	if (IsRunning())
		queue = reader->Connect(next->run, *_pool);
	next->consumers.push_back({reader, queue});
	_state.Replace(std::move(next));

	// The run may have ended before the producer could see this consumer, which then missed the notification
	reader->Notify();
}

bool BlockStream::IsRunning() const
{
	const base::Ref<StreamRun>& run = _state.Get().run;
	return run && !run->End() && !_isEndAnnounced;
}

void BlockStream::Remove(const StreamReader& reader)
{
	const auto isReader = [&reader](const Consumer& consumer) { return consumer.reader.Get() == &reader; };
	auto next = std::make_unique<State>(_state.Get());
	const auto found = std::ranges::find_if(next->consumers, isReader);
	if (found == next->consumers.end())
		return;
	const Consumer removed = *found;
	next->consumers.erase(found);
	_state.Replace(std::move(next));

	// The producer no longer knows the queue, so nothing can follow the end
	if (removed.queue)
		removed.queue->Disconnect();
	removed.reader->CancelRestart();
}

void BlockStream::BeginRun(const StreamInfo& stream, BlockPool& pool)
{
	_pool = &pool;
	_isEndAnnounced = false;
	_runId = ++_lastRunId;
	auto next = std::make_unique<State>(_state.Get());
	next->run = base::MakeRef<StreamRun>(stream);
	for (Consumer& consumer : next->consumers)
		consumer.queue = consumer.reader->Connect(next->run, pool);
	_state.Replace(std::move(next));
}

void BlockStream::Publish(const BlockRef& block)
{
	_state.Read([&block](const State& state)
	{
		for (const Consumer& consumer : state.consumers)
		{
			if (consumer.queue)
				consumer.reader->Push(*consumer.queue, block);
		}
	});
}

void BlockStream::EndRun(RunEnd end)
{
	_state.Read([end](const State& state)
	{
		state.run->SetEnd(end);
		for (const Consumer& consumer : state.consumers)
			consumer.reader->Notify();
	});
}

void BlockStream::ReleaseRun()
{
	if (!_state.Get().run)
		return;
	assert(_state.Get().run->End());
	auto next = std::make_unique<State>(_state.Get());
	next->run = nullptr;
	for (Consumer& consumer : next->consumers)
		consumer.queue = nullptr;
	_state.Replace(std::move(next));
	_pool = nullptr;
}

void BlockStream::CancelRestart()
{
	for (const Consumer& consumer : _state.Get().consumers)
		consumer.reader->CancelRestart();
}

} // namespace dsp
