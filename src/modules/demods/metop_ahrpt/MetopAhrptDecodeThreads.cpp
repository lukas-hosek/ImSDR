// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptDecodeThreads.hpp"

#include "base/Simd.hpp"
#include "base/Thread.hpp"

#include <format>
#include <optional>

namespace modules
{

MetopAhrptDecodeThreads::MetopAhrptDecodeThreads()
{
	for (size_t i = 0; i < kThreads; ++i)
	{
		Worker& worker = _workers[i];
		worker.thread = std::jthread([this, &worker, name = std::format("ahrpt decode {}", i + 1)]
		{
			Run(worker, name);
		});
	}
}

MetopAhrptDecodeThreads::~MetopAhrptDecodeThreads()
{
	_isGivingUp = true;
	for (Worker& worker : _workers)
		worker.wake.release();
}

void MetopAhrptDecodeThreads::Run(Worker& worker, const std::string& name)
{
	base::SetUpCurrentThread(name, base::ThreadPriority::Raised);
	base::FlushTinyNumbersToZero();
	for (;;)
	{
		worker.wake.acquire();
		const std::optional<Window*> window = worker.windows.TryPop();
		if (!window)
			return;
		if (!_isGivingUp)
			worker.decoder.Decode((*window)->samples.Span(), (*window)->result);
		(*window)->isDone = true;
		(*window)->isDone.notify_one();
		--worker.windowCount;
		worker.windowCount.notify_one();
	}
}

void MetopAhrptDecodeThreads::Decode(Window& window)
{
	Worker& worker = _workers[_next];
	_next = (_next + 1) % kThreads;
	++worker.windowCount;
	static_cast<void>(worker.windows.TryPush(&window));
	worker.wake.release();
}

void MetopAhrptDecodeThreads::GiveUp()
{
	_isGivingUp = true;
	for (const Worker& worker : _workers)
	{
		for (int count = worker.windowCount; count != 0; count = worker.windowCount)
			worker.windowCount.wait(count);
	}
	_isGivingUp = false;
}

} // namespace modules
