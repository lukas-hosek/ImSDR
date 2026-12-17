// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/SourcePipeline.hpp"

#include <cassert>
#include <cmath>
#include <utility>

namespace modules
{

constexpr auto kRawQueueDepth = std::chrono::milliseconds(250);
// One block that is being filled and one that has just been handed over
constexpr int kProducerBlocks = 2;

float EffectiveBits(dsp::SampleFormat format)
{
	switch (format)
	{
	case dsp::SampleFormat::Ci8:
	case dsp::SampleFormat::Cu8: return 8;
	// The format has room for more, but the converters behind it have 12 to 14 bits
	case dsp::SampleFormat::Ci16:
	case dsp::SampleFormat::Cf32: break;
	}
	return 12;
}

SourcePipeline::SourcePipeline(std::string name)
	: _frontEnd(_dspStream, _recordStream), _frontEndThread(_frontEnd, std::move(name))
{
	_frontEndThread.SetInput(&_rawStream, kRawQueueDepth);
}

void SourcePipeline::BeginRun(const dsp::StreamInfo& raw, int decimation)
{
	assert(CanBeginRun());
	dsp::StreamInfo dspInfo = raw;
	dspInfo.format = dsp::SampleFormat::Cf32;
	dspInfo.sampleRate = raw.sampleRate / decimation;
	dspInfo.maxBlockSamples = raw.maxBlockSamples / decimation + 1;
	dspInfo.decimation = decimation;
	// Averaging two samples halves the noise, which is half a bit
	dspInfo.effectiveBits = raw.effectiveBits + 0.5f * std::log2(static_cast<float>(decimation));

	const size_t rawBlockSamples = static_cast<size_t>(raw.maxBlockSamples);
	_memories.push_back(std::make_unique<Memory>(
		rawBlockSamples * static_cast<size_t>(dsp::BytesPerSample(raw.format)),
		static_cast<size_t>(dspInfo.maxBlockSamples) * sizeof(std::complex<float>)));
	Memory& memory = *_memories.back();
	_reservations.push_back(memory.raw.Reserve(kProducerBlocks));
	_reservations.push_back(memory.dsp.Reserve(kProducerBlocks));

	_decimation = decimation;
	_rawPool = &memory.raw;
	_frontEnd.PrepareRun(decimation, memory.dsp);
	_dspStream.BeginRun(dspInfo, memory.dsp);
	if (decimation > 1)
		_recordStream.BeginRun(dspInfo, memory.dsp);
	else
		_recordStream.BeginRun(raw, memory.raw);
	_rawStream.BeginRun(raw, memory.raw);
	_isRunGoing = true;
	++_startedRunCount;
}

base::Ref<dsp::Block> SourcePipeline::TryAcquire()
{
	return _rawPool->TryAcquire();
}

void SourcePipeline::Publish(const base::Ref<dsp::Block>& block)
{
	_rawStream.Publish(block);
	if (_decimation == 1)
		_recordStream.Publish(block);
}

void SourcePipeline::EndRun(dsp::RunEnd end)
{
	if (_decimation == 1)
		_recordStream.EndRun(end);
	// Last: the front-end may be finished at once, and then the main thread ends the run everywhere
	_rawStream.EndRun(end);
}

void SourcePipeline::Update()
{
	if (_isRunGoing && _frontEnd.FinishedRunCount() == _startedRunCount)
	{
		_rawStream.ReleaseRun();
		_dspStream.ReleaseRun();
		_recordStream.ReleaseRun();
		_reservations.clear();
		_isRunGoing = false;
	}
	std::erase_if(_memories, [this](const std::unique_ptr<Memory>& memory)
	{
		const bool isInUse = _isRunGoing && memory == _memories.back();
		return !isInUse && memory->IsIdle();
	});
}

void SourcePipeline::CancelRestart()
{
	_dspStream.CancelRestart();
	_recordStream.CancelRestart();
}

void SourcePipeline::Close()
{
	assert(!_isRunGoing);
	_frontEndThread.Close();
}

bool SourcePipeline::IsClosed() const
{
	return _frontEndThread.IsClosed() && _memories.empty();
}

} // namespace modules
