// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ProcessingThread.hpp"

#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

namespace test
{

// Keeps copies of everything that arrives on a stream
class StreamCollector final : public modules::IBlockProcessor
{
public:
	struct Run
	{
		dsp::StreamInfo stream;
		std::vector<dsp::BlockInfo> blocks;
		std::vector<int> blockLengths;
		std::vector<std::byte> bytes;
		uint64_t lostSamples = 0;
		std::vector<dsp::RunEnd> ends;

		uint64_t SampleCount() const { return bytes.size() / static_cast<size_t>(dsp::BytesPerSample(stream.format)); }
	};

	explicit StreamCollector(dsp::BlockStream& stream) : _thread(*this, "collector")
	{
		_thread.SetInput(&stream, std::chrono::milliseconds(500));
	}

	// Finishes what is queued
	void Close()
	{
		_thread.Close();
		while (!_thread.IsClosed())
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	uint64_t TotalSamples() const
	{
		const std::scoped_lock lock(_mutex);
		uint64_t count = 0;
		for (const Run& run : _runs)
			count += run.SampleCount();
		return count;
	}

	std::vector<Run> Runs() const
	{
		const std::scoped_lock lock(_mutex);
		return _runs;
	}

	void ApplySettings() override {}

	void StreamStarted(const dsp::StreamInfo& stream) override
	{
		const std::scoped_lock lock(_mutex);
		_runs.push_back({.stream = stream});
	}

	void Process(const dsp::Block& block) override
	{
		const std::scoped_lock lock(_mutex);
		Run& run = _runs.back();
		run.blocks.push_back(block.Info());
		run.blockLengths.push_back(block.SampleCount());
		run.bytes.insert(run.bytes.end(), block.Bytes().begin(), block.Bytes().end());
	}

	void SamplesLost(uint64_t count) override
	{
		const std::scoped_lock lock(_mutex);
		_runs.back().lostSamples += count;
	}

	void StreamEnded(dsp::RunEnd end) override
	{
		const std::scoped_lock lock(_mutex);
		_runs.back().ends.push_back(end);
	}

private:
	mutable std::mutex _mutex;
	std::vector<Run> _runs;
	modules::ProcessingThread _thread; // last, so that it ends first
};

} // namespace test
