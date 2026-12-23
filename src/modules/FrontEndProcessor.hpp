// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/BlockPool.hpp"
#include "dsp/BlockStream.hpp"
#include "dsp/DcBlock.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/HalfbandDecimator.hpp"
#include "dsp/IqBalancer.hpp"
#include "modules/IBlockProcessor.hpp"
#include "modules/IqCorrections.hpp"
#include "modules/LevelRelay.hpp"

#include <atomic>
#include <complex>
#include <cstdint>
#include <optional>
#include <span>

namespace modules
{

// Turns a source's raw blocks into those of the DSP stream: cf32, upright, decimated and corrected. Decimation keeps
// the middle of the span, or the part around another centre.
class FrontEndProcessor final : public IBlockProcessor
{
public:
	FrontEndProcessor(dsp::BlockStream& dspStream, dsp::BlockStream& recordStream)
		: _dspStream(dspStream), _recordStream(recordStream) {}

	// Main thread, before the raw stream's run begins. The pool is that of the DSP stream's blocks. keptCenter: see
	// SourcePipeline::BeginRun().
	void PrepareRun(int decimation, double keptCenter, dsp::BlockPool& pool);
	// Any thread
	void SetCorrections(const IqCorrections& corrections);
	// Main thread: how many runs have ended, with everything published
	uint32_t FinishedRunCount() const { return _finishedRunCount.load(std::memory_order_acquire); }
	// Main thread: the raw samples' level, before anything is filtered out. The power is that of the last block, the
	// peak the highest one since the last call. Zero while no run is going.
	dsp::SignalLevel TakeRawLevel() { return _rawLevel.Take(); }

	void ApplySettings() override {}
	void StreamStarted(const dsp::StreamInfo& stream) override;
	void Process(const dsp::Block& block) override;
	void SamplesLost(uint64_t count) override;
	void StreamEnded(dsp::RunEnd end) override;

private:
	void MarkNextBlock(const dsp::BlockInfo& info);
	void Balance(std::span<std::complex<float>> samples, bool isReceiverChanged, bool isMirrored);
	void BeginAfresh(); // the next samples don't follow on from the last ones, so no filter may mix them

	dsp::BlockStream& _dspStream;
	dsp::BlockStream& _recordStream;
	std::atomic<bool> _isDcBlockOn = false;
	std::atomic<bool> _isIqBalancerOn = false;
	std::atomic<uint32_t> _finishedRunCount = 0;
	LevelRelay _rawLevel;

	// Set by the main thread between two runs
	int _decimation = 1;
	double _keptCenter = 0;
	dsp::BlockPool* _pool = nullptr;

	std::optional<dsp::DcBlock> _dcBlock;
	std::optional<dsp::FrequencyShifter> _shifter;
	std::optional<dsp::HalfbandCascade> _cascade;
	std::optional<dsp::IqBalancer> _iqBalancer;
	base::AlignedBuffer<std::complex<float>> _undecimated;
	bool _isRunGoing = false;
	bool _wasDcBlockOn = false;
	bool _wasIqBalancerOn = false;
	bool _wasMirrored = false;
	uint64_t _nextSample = 0;
	dsp::BlockInfo _nextInfo; // the flags stay until there is a block that carries them
};

} // namespace modules
