// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/BlockPool.hpp"
#include "dsp/BlockStream.hpp"
#include "dsp/DcBlock.hpp"
#include "dsp/HalfbandDecimator.hpp"
#include "dsp/SignalLevel.hpp"
#include "modules/IBlockProcessor.hpp"

#include <atomic>
#include <cstdint>
#include <optional>

namespace modules
{

// Turns a source's raw blocks into those of the DSP stream: cf32, upright, DC-blocked and decimated
class FrontEndProcessor final : public IBlockProcessor
{
public:
	FrontEndProcessor(dsp::BlockStream& dspStream, dsp::BlockStream& recordStream)
		: _dspStream(dspStream), _recordStream(recordStream) {}

	// Main thread, before the raw stream's run begins. The pool is that of the DSP stream's blocks.
	void PrepareRun(int decimation, dsp::BlockPool& pool);
	// Any thread
	void SetDcBlock(bool isOn) { _isDcBlockOn = isOn; }
	// Main thread: how many runs have ended, with everything published
	uint32_t FinishedRunCount() const { return _finishedRunCount.load(std::memory_order_acquire); }
	// Main thread: the raw samples' level, before anything is filtered out. The power is that of the last block, the
	// peak the highest one since the last call. Zero while no run is going.
	dsp::SignalLevel TakeRawLevel();

	void ApplySettings() override {}
	void StreamStarted(const dsp::StreamInfo& stream) override;
	void Process(const dsp::Block& block) override;
	void SamplesLost(uint64_t count) override;
	void StreamEnded(dsp::RunEnd end) override;

private:
	void MarkNextBlock(const dsp::BlockInfo& info);
	void ReportLevel(const dsp::SignalLevel& level);

	dsp::BlockStream& _dspStream;
	dsp::BlockStream& _recordStream;
	std::atomic<bool> _isDcBlockOn = false;
	std::atomic<uint32_t> _finishedRunCount = 0;
	std::atomic<float> _rawPower = 0;
	std::atomic<float> _rawPeak = 0;

	// Set by the main thread between two runs
	int _decimation = 1;
	dsp::BlockPool* _pool = nullptr;

	std::optional<dsp::DcBlock> _dcBlock;
	std::optional<dsp::HalfbandCascade> _cascade;
	base::AlignedBuffer<std::complex<float>> _undecimated;
	bool _isRunGoing = false;
	bool _wasDcBlockOn = false;
	uint64_t _nextSample = 0;
	dsp::BlockInfo _nextInfo; // the flags stay until there is a block that carries them
};

} // namespace modules
