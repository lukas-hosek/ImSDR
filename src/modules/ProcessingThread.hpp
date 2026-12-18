// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Thread.hpp"
#include "dsp/BlockStream.hpp"
#include "modules/IBlockProcessor.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace modules
{

// Owns a StreamReader and a thread, and drives a processor with them. All methods are for the main thread.
class ProcessingThread final
{
public:
	ProcessingThread(IBlockProcessor& processor, std::string name,
		base::ThreadPriority priority = base::ThreadPriority::Raised);
	~ProcessingThread(); // waits for the thread, unless IsClosed() is already true

	// The blocks that are already queued come first. Null disconnects.
	void SetInput(dsp::BlockStream* stream, std::chrono::milliseconds queueDepth);
	uint32_t InputRunId() const { return _stream != nullptr ? _stream->RunId() : 0; }
	// Until the blocks of the input before the last SetInput() are worked off
	bool IsChangingInput() const { return _hasChange; }
	void Wake(); // settings changed
	void Close(); // finish the queued blocks, then end
	bool IsClosed() const { return _isClosed; }
	dsp::QueueHealth Health() const { return _reader->Health(); } // of this input

private:
	void Disconnect();

	void Run();
	void Handle(const dsp::StreamItem& item);
	void HandleBlock(const dsp::Block& block);
	// Null when the thread has to end
	base::Ref<dsp::StreamReader> NextReader();

	IBlockProcessor& _processor;

	// Main thread only
	dsp::BlockStream* _stream = nullptr;
	base::Ref<dsp::StreamReader> _reader; // never null: the thread waits on it even without a stream

	// From the main thread to the processing thread. The lock is only taken when the input changes.
	std::mutex _changeMutex;
	std::deque<base::Ref<dsp::StreamReader>> _nextReaders; // a null at the end closes the thread
	std::atomic<bool> _hasChange = false;
	std::atomic<bool> _isClosed = false;

	// Processing thread only
	bool _isFirstBlock = true;
	uint64_t _nextSample = 0;

	std::jthread _thread; // last, so that everything it uses exists before and after it
};

} // namespace modules
