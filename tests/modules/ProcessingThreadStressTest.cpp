// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Everything that the main thread may do to processing threads, in random order, while a producer runs

#include "base/TripleBuffer.hpp"
#include "modules/ProcessingThread.hpp"
#include "support/Test.hpp"
#include "support/TestProducer.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <random>
#include <thread>
#include <utility>

using namespace std::chrono_literals;
using dsp::RunEnd;
using modules::ProcessingThread;
using test::kBlockSamples;
using test::TestProducer;
using Random = std::minstd_rand;

// Moves the threads against each other
static void WaitForAMoment(Random& random)
{
	switch (random() % 4)
	{
	case 0: std::this_thread::sleep_for(std::chrono::microseconds(random() % 60)); break;
	case 1: std::this_thread::yield(); break;
	default: break;
	}
}

// Checks everything that IBlockProcessor promises
class CheckingProcessor final : public modules::IBlockProcessor
{
public:
	explicit CheckingProcessor(Random::result_type seed) : _random(seed) {}

	void ApplySettings() override
	{
		settings.Fetch();
		appliedSettings = settings.Get();
		_hasJustAppliedSettings = true;
	}

	void StreamStarted(const dsp::StreamInfo&) override
	{
		isCorrect &= !_isRunGoing && std::exchange(_hasJustAppliedSettings, false);
		_isRunGoing = true;
		_isAwaitingRestart = false;
		_isFirstBlock = true;
		_lostSamples = 0;
	}

	void Process(const dsp::Block& block) override
	{
		isCorrect &= _isRunGoing && std::exchange(_hasJustAppliedSettings, false);
		const uint64_t firstSample = block.Info().firstSample;
		isCorrect &= _isFirstBlock ? _lostSamples == 0 : firstSample == _nextSample + _lostSamples;
		_isFirstBlock = false;
		_lostSamples = 0;
		_nextSample = firstSample + kBlockSamples;
		WaitForAMoment(_random);
		// After the wait: a block that went back to the pool too early would have new content by now
		const std::complex<float> expected = TestProducer::Content(firstSample);
		isCorrect &= std::ranges::all_of(block.Samples(), [expected](auto sample) { return sample == expected; });
	}

	void SamplesLost(uint64_t count) override
	{
		isCorrect &= _lostSamples == 0;
		_lostSamples = count;
	}

	void StreamEnded(RunEnd end) override
	{
		// Without a run, only to say that the restart didn't come
		isCorrect &= _isRunGoing || (_isAwaitingRestart && end == RunEnd::Stopped);
		_isRunGoing = false;
		_isAwaitingRestart = end == RunEnd::Restarting;
	}

	base::TripleBuffer<int> settings;
	std::atomic<int> appliedSettings = 0;

	// Only once the thread is closed
	bool HasSeenTheEnd() const { return !_isRunGoing && !_isAwaitingRestart; }
	bool isCorrect = true;

private:
	Random _random;
	bool _hasJustAppliedSettings = false;
	bool _isRunGoing = false;
	bool _isAwaitingRestart = false;
	bool _isFirstBlock = true;
	uint64_t _nextSample = 0;
	uint64_t _lostSamples = 0;
};

class RandomRound final
{
public:
	explicit RandomRound(Random::result_type seed)
		: _random(seed), _processors{CheckingProcessor(_random()), CheckingProcessor(_random()), CheckingProcessor(_random())},
		  _threads{ProcessingThread(_processors[0], "first"), ProcessingThread(_processors[1], "second"),
			  ProcessingThread(_processors[2], "third")}
	{
	}

	void Run()
	{
		bool isAwaitingRestart = false;
		for (int run = 0; run < 10; ++run)
		{
			const RunEnd end = _random() % 2 == 0 ? RunEnd::Restarting : RunEnd::Stopped;
			RunOnce(end);
			DoSomething(_random() % 2);
			if (_random() % 2 == 0)
				_producer.Release();
			DoSomething(_random() % 2);
			isAwaitingRestart = end == RunEnd::Restarting;
			if (isAwaitingRestart && _random() % 2 == 0)
			{
				_producer.Stream().CancelRestart();
				isAwaitingRestart = false;
			}
		}
		if (isAwaitingRestart)
			_producer.Stream().CancelRestart();
		_producer.Release();
		CheckLastSettings();
		for (ProcessingThread& thread : _threads)
			thread.Close();
		for (const ProcessingThread& thread : _threads)
		{
			while (!thread.IsClosed())
				std::this_thread::sleep_for(100us);
		}
		for (const CheckingProcessor& processor : _processors)
		{
			CHECK(processor.isCorrect);
			CHECK(processor.HasSeenTheEnd());
		}
	}

private:
	void RunOnce(RunEnd end)
	{
		_producer.Begin();
		std::atomic<bool> isStopping = false;
		bool hadBlocks = true;
		std::jthread producing([&, random = Random(_random())] mutable
		{
			while (!isStopping)
			{
				if (random() % 50 == 0)
					_producer.Skip(kBlockSamples);
				hadBlocks &= _producer.Publish();
				WaitForAMoment(random);
			}
			_producer.Stream().EndRun(end);
		});
		DoSomething(_random() % 60);
		isStopping = true;
		DoSomething(_random() % 4); // while it ends
		producing.join();
		CHECK(hadBlocks);
	}

	void DoSomething(unsigned times)
	{
		for (unsigned i = 0; i < times; ++i)
		{
			ProcessingThread& thread = _threads[_random() % _threads.size()];
			switch (_random() % 5)
			{
			case 0: thread.SetInput(nullptr, 5ms); break;
			case 1:
			case 2: thread.SetInput(&_producer.Stream(), std::chrono::milliseconds(_random() % 20)); break;
			case 3: ChangeSettings(); break;
			default: CHECK(thread.Health().fill <= 1); break;
			}
			WaitForAMoment(_random);
		}
	}

	void ChangeSettings()
	{
		++_settings;
		for (size_t i = 0; i < _threads.size(); ++i)
		{
			_processors[i].settings.Write(_settings);
			_threads[i].Wake();
		}
	}

	// Nothing comes after them that would make the threads look again
	void CheckLastSettings()
	{
		ChangeSettings();
		_threads[0].SetInput(nullptr, 5ms);
		const auto hasThem = [this](const CheckingProcessor& processor) { return processor.appliedSettings == _settings; };
		for (int i = 0; i < 2000 && !std::ranges::all_of(_processors, hasThem); ++i)
			std::this_thread::sleep_for(1ms);
		CHECK(std::ranges::all_of(_processors, hasThem));
	}

	Random _random;
	TestProducer _producer;
	std::array<CheckingProcessor, 3> _processors;
	std::array<ProcessingThread, 3> _threads;
	int _settings = 0;
};

TEST(RandomOperations)
{
	for (Random::result_type seed = 1; seed <= 40; ++seed)
		RandomRound(seed).Run();
}
