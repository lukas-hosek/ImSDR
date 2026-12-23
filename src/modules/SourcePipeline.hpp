// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/BlockPool.hpp"
#include "dsp/BlockStream.hpp"
#include "modules/FrontEndProcessor.hpp"
#include "modules/ProcessingThread.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace modules
{

// What every source has between its hardware or file and the rest of ImSDR: the memory, the front-end and both streams.
// The source only delivers raw blocks, from one thread at a time: its producer.
// On the main thread unless noted otherwise.
class SourcePipeline final
{
public:
	explicit SourcePipeline(std::string name);

	dsp::BlockStream& DspStream() { return _dspStream; }
	dsp::BlockStream& RecordStream() { return _recordStream; }
	dsp::QueueHealth Health() const { return _frontEndThread.Health(); } // of the queue in front of the front-end

	// Of the raw samples: see FrontEndProcessor. Only one caller gets each peak.
	dsp::SignalLevel TakeRawLevel() { return _frontEnd.TakeRawLevel(); }
	void SetCorrections(const IqCorrections& corrections) { _frontEnd.SetCorrections(corrections); } // any thread

	// What the Record stream is while the producer delivers raw, which has the decimation 1
	static dsp::StreamInfo RecordStreamInfo(const dsp::StreamInfo& raw, int decimation);
	// Before the producer starts. raw describes its blocks, with the decimation 1. Only while CanBeginRun().
	// keptCenter: the centre of what the decimation keeps, in Hz from that of the span, in the samples as received. The
	// producer gives its blocks the RF of this centre. Not for a source that may switch on the IQ balancer.
	void BeginRun(const dsp::StreamInfo& raw, int decimation, double keptCenter = 0);
	bool CanBeginRun() const { return !_isRunGoing; }
	// When the producer is told to end the run: see dsp::BlockStream
	void AnnounceEnd();

	// Producer's thread: none of these wait. Every block but the last one of a run has a length that the decimation
	// divides. TryAcquire() gives nothing if a consumer holds too many blocks.
	base::Ref<dsp::Block> TryAcquire();
	void Publish(const base::Ref<dsp::Block>& block);
	void EndRun(dsp::RunEnd end);

	// Once per frame: after the end of a run, frees what is no longer used and makes the next run possible
	void Update();
	// The last run ended with Restarting, but there won't be another one
	void CancelRestart();

	void Close(); // only after the run has ended
	bool IsClosed() const; // everyone has given back the blocks

private:
	// The memory of one run. It stays until the slowest consumer is finished with it.
	struct Memory
	{
		explicit Memory(size_t rawBlockBytes, size_t dspBlockBytes) : raw(rawBlockBytes), dsp(dspBlockBytes) {}
		bool IsIdle() const { return raw.IsIdle() && dsp.IsIdle(); }

		dsp::BlockPool raw;
		dsp::BlockPool dsp;
	};

	std::vector<std::unique_ptr<Memory>> _memories; // the current run's last. First, so that it outlives all blocks.
	std::vector<dsp::BlockPool::Reservation> _reservations; // of the producer and the front-end

	dsp::BlockStream _rawStream; // from the producer to the front-end
	dsp::BlockStream _dspStream;
	dsp::BlockStream _recordStream;

	bool _isRunGoing = false;
	uint32_t _startedRunCount = 0;
	int _decimation = 1;
	dsp::BlockPool* _rawPool = nullptr; // of the current run, for the producer: it may not touch _memories

	FrontEndProcessor _frontEnd;
	ProcessingThread _frontEndThread; // last, so that it ends before anything it uses
};

// How precise the samples of a format are before any decimation, in bits
float EffectiveBits(dsp::SampleFormat format);
// The front-end can only divide the rate by powers of two
int LimitDecimation(int wanted, int highest);

} // namespace modules
