// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/SpscQueue.hpp"
#include "dsp/DownConverter.hpp"
#include "dsp/StreamReader.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptFrames.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <semaphore>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace modules
{

// Gets what a MetopAhrptChain finds, in the order of the signal and on the thread that calls the chain
class IMetopAhrptOutput
{
public:
	virtual ~IMetopAhrptOutput() = default;

	// What a window says about the signal: everything but its frames, of which the next window can have some too.
	// time: how many seconds of the run have been decoded with it
	virtual void TakeWindow(const MetopAhrptDecoder::Result& window, double time) = 0;
	// Good or not, and each one once. lostBefore: how many were sent since the last good one and didn't arrive, for a
	// good one. time: when it was received, or the default if the blocks have none.
	virtual void TakeFrame(const MetopAhrptFrame& frame, uint64_t lostBefore,
		std::chrono::system_clock::time_point time) = 0;
};

// Receives Metop's AHRPT from one run of a stream. The calling thread cuts the signal into windows, which overlap, and
// two more threads decode them. All methods are for the calling thread.
class MetopAhrptChain final
{
public:
	MetopAhrptChain(const dsp::StreamInfo& stream, IMetopAhrptOutput& output); // the only place that allocates
	~MetopAhrptChain(); // gives up on what isn't decoded yet

	MetopAhrptChain(const MetopAhrptChain&) = delete;
	MetopAhrptChain& operator=(const MetopAhrptChain&) = delete;

	// offset: where the carrier is, in Hz from the middle of the span. time: of the first sample. Never waits: if the
	// decode threads are too late, a window is thrown away.
	void Process(std::span<const std::complex<float>> samples, double offset,
		std::chrono::system_clock::time_point time);
	void SamplesLost(uint64_t count); // known to be missing before the next ones
	void Jump(); // what comes next is from another time
	// Decodes everything that is still there, and waits for it. Nothing may follow.
	void Finish();

	// Of the windows that wait for the decode threads
	dsp::QueueHealth Health() const;

private:
	using Complex = std::complex<float>;
	using Time = std::chrono::system_clock::time_point;

	static constexpr size_t kWorkers = 2;
	// Each can work on one while four are waiting, and another one is being filled
	static constexpr size_t kWindows = 5 * kWorkers + 1;

	struct Window
	{
		base::AlignedBuffer<Complex> samples;
		double start = 0; // the place of its first sample in the run, at the rate of the decoder
		// A place whose time is known
		double timedPlace = 0;
		Time time;
		MetopAhrptDecoder::Result result;
		std::atomic<bool> isDone = false;
	};

	struct Worker
	{
		MetopAhrptDecoder decoder;
		base::SpscQueue<Window*> windows{kWindows}; // so a push never fails
		std::counting_semaphore<> wake{0}; // once for each window, and once more to end
		std::atomic<bool> isClosing = false;
		std::jthread thread; // last, so that it ends before anything it uses

		void Run(const std::string& name);
	};

	// Where something happened to the samples before they came here
	struct Break
	{
		double place = 0;
		double missing = 0; // samples, at the rate of the decoder
		bool isJump = false;
	};

	void AddBreak(const Break& next);
	void PassBreaks(double place);
	void SendWindow();
	void Collect(bool shouldWait);
	void Deliver(double end, const Window& window);
	uint64_t CountLost(const MetopAhrptFrame& frame);

	IMetopAhrptOutput& _output;
	double _rateRatio; // of the decoder's rate to that of the stream
	dsp::DownConverter _converter;
	base::AlignedBuffer<Complex> _converted;

	std::array<Window, kWindows> _windows;
	std::vector<Window*> _free;
	std::vector<Window*> _sent; // to the workers, in the order of the signal
	Window* _current = nullptr; // is being filled
	size_t _filled = 0;
	size_t _nextWorker = 0;
	double _received = 0; // samples of the run, at the rate of the decoder

	MetopAhrptFrameRow _frames{256}; // with their places in the run
	double _pace = MetopAhrptDecoder::kFrameSamples;
	std::vector<Break> _breaks; // that no frame has passed yet
	// The last good frame, and what happened since then
	std::optional<double> _lastPlace;
	size_t _lastPattern = 0;
	double _missing = 0;
	bool _hasJumped = false;

	uint32_t _gaps = 0; // windows in a row that were thrown away
	double _lostSeconds = 0;
	double _currentGap = 0;
	double _longestGap = 0;

	std::array<Worker, kWorkers> _workers; // last, so that they end before anything they use
};

} // namespace modules
