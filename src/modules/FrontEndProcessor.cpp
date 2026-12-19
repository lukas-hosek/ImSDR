// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/FrontEndProcessor.hpp"

#include "dsp/SampleConversion.hpp"

#include <utility>

namespace modules
{

void FrontEndProcessor::PrepareRun(int decimation, dsp::BlockPool& pool)
{
	_decimation = decimation;
	_pool = &pool;
}

void FrontEndProcessor::SetCorrections(const IqCorrections& corrections)
{
	_isDcBlockOn = corrections.dcBlock;
	_isIqBalancerOn = corrections.iqBalancer;
}

void FrontEndProcessor::StreamStarted(const dsp::StreamInfo& stream)
{
	_dcBlock.emplace(stream.sampleRate);
	_cascade.emplace(_decimation, stream.maxBlockSamples);
	_iqBalancer.emplace(stream.sampleRate / _decimation);
	_undecimated.Reset(_decimation > 1 ? static_cast<size_t>(stream.maxBlockSamples) : 0);
	_nextSample = 0;
	_nextInfo = {};
	_isRunGoing = true;
}

void FrontEndProcessor::MarkNextBlock(const dsp::BlockInfo& info)
{
	const dsp::BlockInfo waiting = _nextInfo;
	_nextInfo = info;
	_nextInfo.firstSample = _nextSample;
	_nextInfo.retuned |= waiting.retuned;
	_nextInfo.samplesLost |= waiting.samplesLost;
	_nextInfo.jumped |= waiting.jumped;
	_nextInfo.dcBlocked = _wasDcBlockOn;
	_nextInfo.mirrored = false;
}

// After the decimation, where there are fewer samples. The images are still mirrored around the centre there.
void FrontEndProcessor::Balance(std::span<std::complex<float>> samples, bool isRetuned, bool isMirrored)
{
	const bool isOn = _isIqBalancerOn.load(std::memory_order_relaxed);
	const bool wasOn = std::exchange(_wasIqBalancerOn, isOn);
	// The other way round, the receiver's imbalance is another one
	const bool isTurnedAround = std::exchange(_wasMirrored, isMirrored) != isMirrored;
	if (!isOn)
		return;
	if (!wasOn || isTurnedAround)
		_iqBalancer->Reset();
	else if (isRetuned)
		_iqBalancer->Restart();
	_iqBalancer->Process(samples);
}

void FrontEndProcessor::Process(const dsp::Block& block)
{
	const bool isDcBlockOn = _isDcBlockOn.load(std::memory_order_relaxed);
	if (isDcBlockOn && !_wasDcBlockOn)
		_dcBlock->Reset();
	_wasDcBlockOn = isDcBlockOn;
	MarkNextBlock(block.Info());
	// Otherwise the filters would mix the signals from before and after
	if (block.Info().jumped || block.Info().retuned || block.Info().samplesLost)
		_cascade->Reset();

	const base::Ref<dsp::Block> output = _pool->TryAcquire();
	if (!output)
	{
		// Somebody holds more blocks than it has reserved. The gap in the count tells all consumers.
		SamplesLost(static_cast<uint64_t>(block.SampleCount()));
		return;
	}
	// Only then is there room for all samples in the block
	if (_decimation == 1)
		output->Prepare(_nextInfo, dsp::SampleFormat::Cf32, block.SampleCount());
	const std::span<std::complex<float>> samples = _decimation == 1 ? output->WritableSamples()
		: _undecimated.Span().first(static_cast<size_t>(block.SampleCount()));
	dsp::ConvertToFloat(block.Bytes(), block.Format(), block.Info().mirrored, samples);
	_rawLevel.Report(dsp::MeasureLevel(samples));
	if (isDcBlockOn)
		_dcBlock->Process(samples);

	int sampleCount = block.SampleCount();
	if (_decimation > 1)
	{
		output->Prepare(_nextInfo, dsp::SampleFormat::Cf32, sampleCount / _decimation + 1);
		sampleCount = _cascade->Process(samples, output->WritableSamples().data());
		output->Prepare(_nextInfo, dsp::SampleFormat::Cf32, sampleCount);
	}
	if (sampleCount == 0)
		return;
	Balance(output->WritableSamples(), _nextInfo.retuned, block.Info().mirrored);

	_dspStream.Publish(output);
	if (_decimation > 1)
		_recordStream.Publish(output);
	_nextSample += static_cast<uint64_t>(sampleCount);
	_nextInfo = {};
}

void FrontEndProcessor::SamplesLost(uint64_t count)
{
	_cascade->Reset();
	_nextSample += count / static_cast<uint64_t>(_decimation);
}

void FrontEndProcessor::StreamEnded(dsp::RunEnd end)
{
	// The second end, after a cancelled restart. The source cancels it on the other streams by itself.
	if (!std::exchange(_isRunGoing, false))
		return;
	_dspStream.EndRun(end);
	if (_decimation > 1)
		_recordStream.EndRun(end);
	_rawLevel.Clear();
	_finishedRunCount.fetch_add(1, std::memory_order_release);
}

} // namespace modules
