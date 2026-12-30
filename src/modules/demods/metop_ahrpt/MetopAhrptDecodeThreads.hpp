// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/SpscQueue.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"

#include <array>
#include <atomic>
#include <complex>
#include <cstddef>
#include <semaphore>
#include <string>
#include <thread>

namespace modules
{

// Decode windows for one MetopAhrptChain after the other. They stay when a run ends, as the system raises the priority
// of only so many new threads in a while: pressing Play often enough would use that up for the whole app.
class MetopAhrptDecodeThreads final
{
public:
	static constexpr size_t kThreads = 2;
	static constexpr size_t kMostWindows = 5 * kThreads; // each thread can work on one while four are waiting

	struct Window
	{
		base::AlignedBuffer<std::complex<float>> samples;
		MetopAhrptDecoder::Result result;
		std::atomic<bool> isDone = false;
	};

	MetopAhrptDecodeThreads(); // the only place that allocates
	~MetopAhrptDecodeThreads();

	MetopAhrptDecodeThreads(const MetopAhrptDecodeThreads&) = delete;
	MetopAhrptDecodeThreads& operator=(const MetopAhrptDecodeThreads&) = delete;

	// Both are for one thread at a time
	void Decode(Window& window); // at most kMostWindows until they are done
	void GiveUp(); // on all windows. Once it returns, none of them is used any more.

private:
	struct Worker
	{
		MetopAhrptDecoder decoder;
		base::SpscQueue<Window*> windows{kMostWindows}; // so a push never fails
		std::counting_semaphore<> wake{0}; // once for each window, and once more to end
		std::atomic<int> windowCount = 0; // that it still uses
		std::jthread thread; // last, so that it ends before anything it uses
	};

	void Run(Worker& worker, const std::string& name);

	std::atomic<bool> _isGivingUp = false;
	size_t _next = 0; // worker
	std::array<Worker, kThreads> _workers; // last, for the same reason
};

} // namespace modules
