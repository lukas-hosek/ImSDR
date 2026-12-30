// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Snapshot.hpp"
#include "dsp/StreamReader.hpp"

#include <cstdint>
#include <vector>

namespace dsp
{

// Delivers the blocks of one producer at a time to any number of consumers.
// On the main thread unless noted otherwise.
class BlockStream final
{
public:
	void Add(base::Ref<StreamReader> reader); // joins a run that is already going, unless its end was announced
	void Remove(const StreamReader& reader); // it can still read the blocks it has, then Ended

	// Before the producer starts: allocates the queues and their blocks. The pool has to outlive the run's blocks.
	void BeginRun(const StreamInfo& stream, BlockPool& pool);
	// When the producer has been told to end the run. A consumer that comes after that waits for the next one, as it
	// would only get the last moment of this one.
	void AnnounceEnd() { _isEndAnnounced = true; }
	bool IsRunning() const; // until the end is announced
	// Of the latest run, 0 before the first one. The runs of other streams have other numbers.
	uint32_t RunId() const { return _runId; }
	void Publish(const BlockRef& block); // producer's thread: never waits
	void EndRun(RunEnd end); // producer's thread, after its last Publish()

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
	BlockPool* _pool = nullptr; // of the current run
	bool _isEndAnnounced = false; // of the current run
	uint32_t _runId = 0;
	static inline uint32_t _lastRunId = 0; // of all streams
};

} // namespace dsp
