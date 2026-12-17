// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Snapshot.hpp"
#include "dsp/StreamReader.hpp"

#include <vector>

namespace dsp
{

// Delivers the blocks of one producer at a time to any number of consumers.
// On the main thread unless noted otherwise.
class BlockStream final
{
public:
	void Add(base::Ref<StreamReader> reader); // joins a run that is already going
	void Remove(const StreamReader& reader);  // it can still read the blocks it has, then Ended

	// Before the producer starts: allocates the queues and their blocks. The pool has to outlive the run's blocks.
	void BeginRun(const StreamInfo& stream, BlockPool& pool);
	void Publish(const BlockRef& block); // producer's thread: never waits
	void EndRun(RunEnd end);             // producer's thread, after its last Publish()

	// Once the producer is finished with the run: lets go of its queues, so that the pool can become idle
	void ReleaseRun();
	// The last run ended with Restarting, but the next one can't start
	void CancelRestart();

private:
	struct Consumer
	{
		base::Ref<StreamReader> reader;
		base::Ref<StreamQueue> queue; // none between two runs
	};

	struct State
	{
		base::Ref<StreamRun> run; // none between two runs
		std::vector<Consumer> consumers;
	};

	base::Snapshot<State> _state; // the main thread writes it, the producer's thread reads it
	BlockPool* _pool = nullptr;   // of the current run
};

} // namespace dsp
