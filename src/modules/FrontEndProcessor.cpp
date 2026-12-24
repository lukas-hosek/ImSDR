// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/FrontEndProcessor.hpp"

#include "dsp/SampleConversion.hpp"

#include <cassert>
#include <utility>

namespace modules
{

// Of the decimated span. In its outer 10%, there may be folded signals.
constexpr double kKeptShare = 0.45;

void FrontEndProcessor::PrepareRun(int decimation, double keptCenter, dsp::BlockPool& pool)
{
	assert(keptCenter == 0 || decimation > 1);
	_decimation = decimation;
	_keptCenter = keptCenter;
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
	_decimator.emplace(stream.sampleRate, _decimation, kKeptShare * stream.sampleRate / _decimation);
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
	_nextInfo.readjusted |= waiting.readjusted;
	_nextInfo.samplesLost |= waiting.samplesLost;
	_nextInfo.jumped |= waiting.jumped;
	_nextInfo.dcBlocked = _wasDcBlockOn;
	_nextInfo.mirrored = false;
}

// After the decimation, where there are fewer samples. The images are still mirrored around the centre there.
void FrontEndProcessor::Balance(std::span<std::complex<float>> samples, bool isReceiverChanged, bool isMirrored)
{
	const bool isOn = _isIqBalancerOn.load(std::memory_order_relaxed);
	const bool wasOn = std::exchange(_wasIqBalancerOn, isOn);
	// The other way round, the receiver's imbalance is another one
	const bool isTurnedAround = std::exchange(_wasMirrored, isMirrored) != isMirrored;
	if (!isOn)
		return;
	assert(_keptCenter == 0); // the images would be mirrored around another frequency
	if (!wasOn || isTurnedAround)
		_iqBalancer->Reset();
	else if (isReceiverChanged)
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
	if (block.Info().jumped || block.Info().retuned || block.Info().samplesLost)
		BeginAfresh();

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
		// In a mirrored span, the kept part was on the other side before the samples were turned upright
		_decimator->SetShift(block.Info().mirrored ? _keptCenter : -_keptCenter);
		sampleCount = _decimator->Process(samples, output->WritableSamples().data());
		output->Prepare(_nextInfo, dsp::SampleFormat::Cf32, sampleCount);
	}
	if (sampleCount == 0)
		return;
	Balance(output->WritableSamples(), _nextInfo.retuned || _nextInfo.readjusted, block.Info().mirrored);

	_dspStream.Publish(output);
	if (_decimation > 1)
		_recordStream.Publish(output);
	_nextSample += static_cast<uint64_t>(sampleCount);
	_nextInfo = {};
}

void FrontEndProcessor::BeginAfresh()
{
	_decimator->Reset();
	_iqBalancer->Interrupt();
}

void FrontEndProcessor::SamplesLost(uint64_t count)
{
	BeginAfresh();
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
