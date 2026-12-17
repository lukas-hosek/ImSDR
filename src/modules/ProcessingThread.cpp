// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/ProcessingThread.hpp"

#include "base/Simd.hpp"

#include <utility>

namespace modules
{

ProcessingThread::ProcessingThread(IBlockProcessor& processor, std::string name, base::ThreadPriority priority)
	: _processor(processor), _reader(base::MakeRef<dsp::StreamReader>(std::chrono::milliseconds(0))),
	  _nextReaders({_reader}), _hasChange(true)
{
	_thread = std::jthread([this, name = std::move(name), priority]
	{
		base::SetUpCurrentThread(name, priority);
		base::FlushTinyNumbersToZero();
		Run();
		_isClosed = true;
	});
}

ProcessingThread::~ProcessingThread()
{
	Close();
}

void ProcessingThread::SetInput(dsp::BlockStream* stream, std::chrono::milliseconds queueDepth)
{
	Disconnect();
	const auto next = base::MakeRef<dsp::StreamReader>(queueDepth);
	if (stream != nullptr)
		stream->Add(next);
	_stream = stream;
	const base::Ref<dsp::StreamReader> previous = std::exchange(_reader, next);
	{
		const std::scoped_lock lock(_changeMutex);
		_nextReaders.push_back(_reader);
		_hasChange = true;
	}
	previous->Wake();
}

void ProcessingThread::Disconnect()
{
	if (_stream != nullptr)
		_stream->Remove(*_reader);
	_stream = nullptr;
}

void ProcessingThread::Wake()
{
	_reader->Wake();
}

void ProcessingThread::Close()
{
	Disconnect();
	{
		const std::scoped_lock lock(_changeMutex);
		_nextReaders.push_back(nullptr);
		_hasChange = true;
	}
	_reader->Wake();
}

base::Ref<dsp::StreamReader> ProcessingThread::NextReader()
{
	const std::scoped_lock lock(_changeMutex);
	const base::Ref<dsp::StreamReader> next = std::move(_nextReaders.front());
	_nextReaders.pop_front();
	_hasChange = !_nextReaders.empty();
	return next;
}

void ProcessingThread::Run()
{
	while (const base::Ref<dsp::StreamReader> reader = NextReader())
	{
		// A call of Wake() that came just before the new input is forgotten together with the old reader
		_processor.ApplySettings();
		// A change of the input is announced after the reader was removed from its stream. So everything it will ever
		// deliver is there by then, and is worked off below.
		while (!_hasChange)
		{
			const dsp::StreamItem item = reader->Read();
			if (item.kind == dsp::StreamItem::Kind::Nothing)
				_processor.ApplySettings();
			else
				Handle(item);
		}
		for (dsp::StreamItem item = reader->TryRead(); item.kind != dsp::StreamItem::Kind::Nothing;
			item = reader->TryRead())
			Handle(item);
	}
}

void ProcessingThread::Handle(const dsp::StreamItem& item)
{
	switch (item.kind)
	{
	case dsp::StreamItem::Kind::Started:
		_processor.ApplySettings();
		_processor.StreamStarted(item.stream);
		_isFirstBlock = true;
		break;
	case dsp::StreamItem::Kind::Block: HandleBlock(*item.block); break;
	case dsp::StreamItem::Kind::Ended: _processor.StreamEnded(item.end); break;
	case dsp::StreamItem::Kind::Nothing: break;
	}
}

void ProcessingThread::HandleBlock(const dsp::Block& block)
{
	// The first block can have any number, because a module may join a run that is already going
	const uint64_t firstSample = block.Info().firstSample;
	if (!_isFirstBlock && firstSample > _nextSample)
		_processor.SamplesLost(firstSample - _nextSample);
	_isFirstBlock = false;
	_nextSample = firstSample + static_cast<uint64_t>(block.SampleCount());

	_processor.ApplySettings();
	_processor.Process(block);
}

} // namespace modules
