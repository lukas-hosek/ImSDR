// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptChain.hpp"

#include "base/Simd.hpp"
#include "base/Thread.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <format>
#include <limits>

namespace modules
{

constexpr double kPassband = 1.95e6; // Hz, on both sides: a little more than the signal has
constexpr size_t kMostBreaks = 256;
constexpr size_t kOverlap = MetopAhrptDecoder::kWindowSamples - MetopAhrptDecoder::kWindowStep;
constexpr auto kSilentStart = static_cast<size_t>(MetopAhrptDecoder::kMarginSamples);

void MetopAhrptChain::Worker::Run(const std::string& name)
{
	base::SetUpCurrentThread(name, base::ThreadPriority::Raised);
	base::FlushTinyNumbersToZero();
	for (;;)
	{
		wake.acquire();
		const std::optional<Window*> window = windows.TryPop();
		if (!window || isClosing)
			return;
		decoder.Decode((*window)->samples.Span(), (*window)->result);
		(*window)->isDone = true;
		(*window)->isDone.notify_one();
	}
}

MetopAhrptChain::MetopAhrptChain(const dsp::StreamInfo& stream, IMetopAhrptOutput& output)
	: _output(output), _rateRatio(MetopAhrptDecoder::kSampleRate / stream.sampleRate),
	  _converter(stream.sampleRate, MetopAhrptDecoder::kSampleRate, kPassband, stream.maxBlockSamples),
	  _converted(static_cast<size_t>(_converter.MaxOutputSamples()))
{
	_free.reserve(kWindows);
	_sent.reserve(kWindows);
	_breaks.reserve(kMostBreaks);
	for (Window& window : _windows)
	{
		window.samples.Reset(MetopAhrptDecoder::kWindowSamples);
		_free.push_back(&window);
	}
	// The margin of the first window
	_current = _free.back();
	_free.pop_back();
	std::ranges::fill(_current->samples.Span().first(kSilentStart), Complex());
	_current->start = -static_cast<double>(kSilentStart);
	_filled = kSilentStart;

	for (size_t i = 0; i < kWorkers; ++i)
	{
		Worker& worker = _workers[i];
		worker.thread = std::jthread([&worker, name = std::format("ahrpt decode {}", i + 1)] { worker.Run(name); });
	}
}

MetopAhrptChain::~MetopAhrptChain()
{
	for (Worker& worker : _workers)
	{
		worker.isClosing = true;
		worker.wake.release();
	}
}

void MetopAhrptChain::Process(std::span<const Complex> samples, double offset, Time time)
{
	_current->timedPlace = _received;
	_current->time = time;
	_converter.SetCenter(offset);
	const int count = _converter.Process(samples, _converted.Data());
	std::span<const Complex> rest = _converted.Span().first(static_cast<size_t>(count));
	while (!rest.empty())
	{
		const std::span<Complex> room = _current->samples.Span().subspan(_filled);
		const std::span<const Complex> part = rest.first(std::min(rest.size(), room.size()));
		std::ranges::copy(part, room.begin());
		rest = rest.subspan(part.size());
		_filled += part.size();
		_received += static_cast<double>(part.size());
		if (part.size() == room.size())
			SendWindow();
	}
	Collect(false);
}

void MetopAhrptChain::SamplesLost(uint64_t count)
{
	AddBreak({.place = _received, .missing = static_cast<double>(count) * _rateRatio});
}

void MetopAhrptChain::Jump()
{
	AddBreak({.place = _received, .isJump = true});
}

void MetopAhrptChain::Finish()
{
	// So that none has to be thrown away
	Collect(true);
	// The margin at the end can need a window of its own
	const auto lastPlace = static_cast<double>(MetopAhrptDecoder::kWindowSamples) - MetopAhrptDecoder::kMarginSamples;
	const int windows = static_cast<double>(_filled) > lastPlace ? 2 : 1;
	for (int i = 0; i < windows; ++i)
	{
		std::ranges::fill(_current->samples.Span().subspan(_filled), Complex());
		SendWindow();
	}
	Collect(true);
	Deliver(std::numeric_limits<double>::infinity(), *_current);
}

dsp::QueueHealth MetopAhrptChain::Health() const
{
	return {
		.fill = static_cast<float>(_sent.size()) / (kWindows - 1),
		.gaps = _gaps,
		.lostSeconds = _lostSeconds,
		.longestGap = _longestGap,
	};
}

void MetopAhrptChain::AddBreak(const Break& next)
{
	// Without room, two count as one, which only matters for the frames between them
	if (_breaks.size() < _breaks.capacity())
		_breaks.push_back(next);
	else
	{
		_breaks.back().missing += next.missing;
		_breaks.back().isJump |= next.isJump;
	}
}

// Those before this place
void MetopAhrptChain::PassBreaks(double place)
{
	const auto end = std::ranges::find_if(_breaks, [place](const Break& next) { return next.place >= place; });
	for (auto passed = _breaks.begin(); passed != end; ++passed)
	{
		_missing += passed->missing;
		_hasJumped |= passed->isJump;
	}
	_breaks.erase(_breaks.begin(), end);
}

// Hands a full window to the next worker, and begins another one with the end of it
void MetopAhrptChain::SendWindow()
{
	Collect(false);
	const std::span<const Complex> end = _current->samples.Span().last(kOverlap);
	_filled = kOverlap;
	if (_free.empty())
	{
		_gaps += _currentGap == 0 ? 1 : 0;
		constexpr double kSeconds = MetopAhrptDecoder::kWindowStep / MetopAhrptDecoder::kSampleRate;
		_currentGap += kSeconds;
		_lostSeconds += kSeconds;
		_longestGap = std::max(_longestGap, _currentGap);
		static_assert(kOverlap <= MetopAhrptDecoder::kWindowStep);
		std::ranges::copy(end, _current->samples.Data());
		_current->start += static_cast<double>(MetopAhrptDecoder::kWindowStep);
		return;
	}
	_currentGap = 0;
	Window* const next = _free.back();
	_free.pop_back();
	std::ranges::copy(end, next->samples.Data());
	next->start = _current->start + static_cast<double>(MetopAhrptDecoder::kWindowStep);
	next->timedPlace = _current->timedPlace;
	next->time = _current->time;

	_sent.push_back(_current);
	Worker& worker = _workers[_nextWorker];
	_nextWorker = (_nextWorker + 1) % kWorkers;
	Window* sent = _current;
	static_cast<void>(worker.windows.TryPush(std::move(sent)));
	worker.wake.release();
	_current = next;
}

// What the workers have finished, but only in the order of the signal
void MetopAhrptChain::Collect(bool shouldWait)
{
	while (!_sent.empty())
	{
		Window& window = *_sent.front();
		if (shouldWait)
			window.isDone.wait(false);
		else if (!window.isDone)
			return;
		window.isDone = false;
		_sent.erase(_sent.begin());

		if (window.result.hasSignal)
			_pace = window.result.pace;
		// The next window has the frames from half a frame before this place on
		const double end = window.start + static_cast<double>(MetopAhrptDecoder::kWindowSamples)
			- MetopAhrptDecoder::kMarginSamples;
		_output.TakeWindow(window.result, end / MetopAhrptDecoder::kSampleRate);
		for (MetopAhrptFrame frame : window.result.frames.Frames())
		{
			frame.place += window.start;
			_frames.Add(frame);
		}
		Deliver(end - 0.75 * MetopAhrptDecoder::kFrameSamples, window);
		_free.push_back(&window);
	}
}

// All frames before a place. window: the latest one, for the time.
void MetopAhrptChain::Deliver(double end, const Window& window)
{
	_frames.TakeBefore(end,
		[&](const MetopAhrptFrame& frame)
		{
			using namespace std::chrono;
			Time time = window.time;
			if (time != Time())
			{
				const duration<double> later((frame.place - window.timedPlace) / MetopAhrptDecoder::kSampleRate);
				time += duration_cast<system_clock::duration>(later);
			}
			_output.TakeFrame(frame, frame.isGood ? CountLost(frame) : 0, time);
		});
	PassBreaks(end);
}

// How many frames were sent between the last good one and this one
uint64_t MetopAhrptChain::CountLost(const MetopAhrptFrame& frame)
{
	PassBreaks(frame.place + MetopAhrptDecoder::kFrameSamples / 2);
	uint64_t lost = 0;
	if (_lastPlace && !_hasJumped)
	{
		// At least so many, as more samples can be missing than anyone knows. The puncturing tells the number modulo
		// 3. Beside a break, a place is only roughly known, and after a dropout, the pace may have changed.
		constexpr double kMostChange = 25e-6; // by the Doppler effect in a pass
		const double distance = (frame.place - *_lastPlace + _missing) / _pace;
		const double least = distance - std::min(0.2 + kMostChange * distance, 1.5);
		auto number = static_cast<uint64_t>(std::max(1.0, std::ceil(least)));
		while (MetopAhrptFrame::PatternAfter(_lastPattern, number) != frame.pattern)
			++number;
		lost = number - 1;
	}
	_lastPlace = frame.place;
	_lastPattern = frame.pattern;
	_missing = 0;
	_hasJumped = false;
	return lost;
}

} // namespace modules
