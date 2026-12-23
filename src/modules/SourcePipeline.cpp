// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/SourcePipeline.hpp"

#include <algorithm>
#include <bit>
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

int LimitDecimation(int wanted, int highest)
{
	return static_cast<int>(std::bit_floor(static_cast<unsigned>(std::clamp(wanted, 1, highest))));
}

SourcePipeline::SourcePipeline(std::string name)
	: _frontEnd(_dspStream, _recordStream), _frontEndThread(_frontEnd, std::move(name))
{
	_frontEndThread.SetInput(&_rawStream, kRawQueueDepth);
}

static dsp::StreamInfo DspStreamInfo(const dsp::StreamInfo& raw, int decimation)
{
	dsp::StreamInfo info = raw;
	info.format = dsp::SampleFormat::Cf32;
	info.sampleRate = raw.sampleRate / decimation;
	info.maxBlockSamples = raw.maxBlockSamples / decimation + 1;
	info.decimation = decimation;
	// Averaging two samples halves the noise, which is half a bit
	info.effectiveBits = raw.effectiveBits + 0.5f * std::log2(static_cast<float>(decimation));
	return info;
}

dsp::StreamInfo SourcePipeline::RecordStreamInfo(const dsp::StreamInfo& raw, int decimation)
{
	return decimation > 1 ? DspStreamInfo(raw, decimation) : raw;
}

void SourcePipeline::BeginRun(const dsp::StreamInfo& raw, int decimation, double keptCenter)
{
	assert(CanBeginRun());
	const dsp::StreamInfo dspInfo = DspStreamInfo(raw, decimation);

	const size_t rawBlockSamples = static_cast<size_t>(raw.maxBlockSamples);
	_memories.push_back(std::make_unique<Memory>(
		rawBlockSamples * static_cast<size_t>(dsp::BytesPerSample(raw.format)),
		static_cast<size_t>(dspInfo.maxBlockSamples) * sizeof(std::complex<float>)));
	Memory& memory = *_memories.back();
	_reservations.push_back(memory.raw.Reserve(kProducerBlocks));
	_reservations.push_back(memory.dsp.Reserve(kProducerBlocks));

	_decimation = decimation;
	_rawPool = &memory.raw;
	_frontEnd.PrepareRun(decimation, keptCenter, memory.dsp);
	_dspStream.BeginRun(dspInfo, memory.dsp);
	_recordStream.BeginRun(RecordStreamInfo(raw, decimation), decimation > 1 ? memory.dsp : memory.raw);
	_rawStream.BeginRun(raw, memory.raw);
	_isRunGoing = true;
	++_startedRunCount;
}

void SourcePipeline::AnnounceEnd()
{
	_dspStream.AnnounceEnd();
	_recordStream.AnnounceEnd();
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
