// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/Thread.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptChain.hpp"
#include "support/AhrptSignal.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <numbers>
#include <optional>
#include <random>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

using modules::MetopAhrptChain;
using modules::MetopAhrptDecodeThreads;
using modules::MetopAhrptDecoder;
using modules::MetopAhrptFrame;
using test::AhrptSignal;
using namespace std::chrono_literals;

using ChainSamples = std::vector<std::complex<float>>;
constexpr auto kReceivedTime = std::chrono::sys_days(std::chrono::May / 9 / 2026) + 9h;

// Notes the frames by their numbers
class FrameCollector final : public modules::IMetopAhrptOutput
{
public:
	struct Received
	{
		size_t number = 0;
		uint64_t lostBefore = 0;
		std::chrono::system_clock::time_point time;
	};

	explicit FrameCollector(const AhrptSignal& signal) : _signal(signal) { frames.reserve(2 * signal.Frames().size()); }

	void TakeWindow(const MetopAhrptDecoder::Result& window, double) override
	{
		++windows;
		windowsWithSignal += window.hasSignal ? 1 : 0;
	}

	void TakeFrame(const MetopAhrptFrame& frame, uint64_t lostBefore,
		std::chrono::system_clock::time_point time) override
	{
		if (!frame.isGood)
			return;
		const std::optional<size_t> number = _signal.NumberOf(frame.bytes);
		CHECK(number.has_value());
		if (number)
			frames.push_back({*number, lostBefore, time});
	}

	std::vector<Received> frames;
	int windows = 0;
	int windowsWithSignal = 0;

private:
	const AhrptSignal& _signal;
};

// Sends blocks as a source does, but as fast as the decoder can take them
class ChainFeeder final
{
public:
	ChainFeeder(MetopAhrptChain& chain, double sampleRate, size_t blockSamples, double offset)
		: offset(offset), _chain(chain), _sampleRate(sampleRate), _blockSamples(blockSamples)
	{
	}

	void Send(std::span<const std::complex<float>> samples)
	{
		while (!samples.empty())
		{
			const std::span<const std::complex<float>> block = samples.first(std::min(samples.size(), _blockSamples));
			SendBlock(block);
			while (_chain.Health().fill > 0.3f)
			{
				std::this_thread::sleep_for(1ms);
				SendBlock({});
			}
			samples = samples.subspan(block.size());
		}
	}

	void SendBlock(std::span<const std::complex<float>> block)
	{
		const std::chrono::duration<double> later(static_cast<double>(_sent) / _sampleRate);
		_chain.Process(block, offset,
			kReceivedTime + std::chrono::duration_cast<std::chrono::system_clock::duration>(later));
		_sent += block.size();
	}

	double offset;

private:
	MetopAhrptChain& _chain;
	double _sampleRate;
	size_t _blockSamples;
	uint64_t _sent = 0;
};

static dsp::StreamInfo ChainStream(double sampleRate, size_t blockSamples)
{
	return {.sampleRate = sampleRate, .maxBlockSamples = static_cast<int>(blockSamples)};
}

// Everything between two frames that arrived is counted
static void CheckLosses(std::span<const FrameCollector::Received> frames)
{
	for (size_t i = 1; i < frames.size(); ++i)
	{
		CHECK(frames[i].number > frames[i - 1].number);
		CHECK_EQUAL(frames[i].lostBefore, frames[i].number - frames[i - 1].number - 1);
	}
}

static size_t PlaceInSamples(double frame, double sampleRate)
{
	return static_cast<size_t>(AhrptSignal::PlaceOf(frame, sampleRate));
}

TEST(EachFrameArrivesOnceAndInOrderWhateverTheBlocks)
{
	constexpr double kRate = 6e6;
	const AhrptSignal signal(120);
	const ChainSamples samples = signal.Samples(kRate, 9, 40e3);
	for (const size_t blockSamples : {1'000, 131'072, 500'000})
	{
		FrameCollector output(signal);
		MetopAhrptDecodeThreads threads;
		MetopAhrptChain chain(ChainStream(kRate, blockSamples), threads, output);
		ChainFeeder feeder(chain, kRate, blockSamples, 40e3);
		feeder.Send(samples);
		chain.Finish();
		CHECK_EQUAL(output.frames.size(), signal.Frames().size());
		CHECK(output.windows >= 5 && output.windowsWithSignal >= 5);
		CHECK_EQUAL(chain.Health().gaps, 0u);
		for (size_t i = 0; i < output.frames.size(); ++i)
		{
			CHECK_EQUAL(output.frames[i].number, i);
			CHECK_EQUAL(output.frames[i].lostBefore, 0u);
			const std::chrono::duration<double> time = output.frames[i].time - kReceivedTime;
			CHECK_NEAR(time.count(), AhrptSignal::PlaceOf(static_cast<double>(i), 1), 20e-6);
		}
	}
}

TEST(FramesArriveAtOtherSampleRates)
{
	const AhrptSignal signal(30, 2);
	for (const double rate : {4e6, 14e6 / 3, 10e6, 20e6})
	{
		constexpr size_t kBlockSamples = 65'536;
		FrameCollector output(signal);
		MetopAhrptDecodeThreads threads;
		MetopAhrptChain chain(ChainStream(rate, kBlockSamples), threads, output);
		ChainFeeder(chain, rate, kBlockSamples, -100e3).Send(signal.Samples(rate, 10, -100e3));
		chain.Finish();
		CHECK_EQUAL(output.frames.size(), signal.Frames().size());
		CheckLosses(output.frames);
	}
	// Far too narrow
	for (const double rate : {62.5e3, 1e6})
	{
		constexpr size_t kBlockSamples = 4'096;
		FrameCollector output(signal);
		MetopAhrptDecodeThreads threads;
		MetopAhrptChain chain(ChainStream(rate, kBlockSamples), threads, output);
		ChainFeeder(chain, rate, kBlockSamples, 0).Send(ChainSamples(static_cast<size_t>(rate / 5), {0.1f, 0.0f}));
		chain.Finish();
		CHECK(output.frames.empty());
	}
}

TEST(LostFramesAreCounted)
{
	constexpr double kRate = 6e6;
	constexpr size_t kBlockSamples = 16'384;
	const AhrptSignal signal(150, 3);
	const ChainSamples samples = signal.Samples(kRate, 10, 40e3);
	struct Loss
	{
		double place = 0; // in frames
		double frames = 0;
		bool isKnown = false; // the source says how much it is
	};
	constexpr double kSample = AhrptSignal::kFrameRate / kRate; // in frames
	const std::vector<Loss> losses = {{20.3, 50 * kSample, false}, {30.6, 700 * kSample, true}, {40.5, 0.05, false},
		{40.99, 0.05, true}, {50.2, 0.8, false}, {60.5, 2.4, false}, {70.3, 5.3, true}, {90.8, 25.9, true}};
	FrameCollector output(signal);
	MetopAhrptDecodeThreads threads;
	MetopAhrptChain chain(ChainStream(kRate, kBlockSamples), threads, output);
	ChainFeeder feeder(chain, kRate, kBlockSamples, 40e3);
	size_t next = 0;
	for (const Loss& loss : losses)
	{
		const size_t first = PlaceInSamples(loss.place, kRate);
		const size_t last = PlaceInSamples(loss.place + loss.frames, kRate);
		feeder.Send(std::span(samples).subspan(next, first - next));
		if (loss.isKnown)
			chain.SamplesLost(last - first);
		next = last;
	}
	feeder.Send(std::span(samples).subspan(next));
	chain.Finish();
	CheckLosses(output.frames);
	CHECK(output.frames.front().number == 0 && output.frames.back().number == signal.Frames().size() - 1);
	// Those that were cut by the larger losses, and between them
	CHECK_EQUAL(output.frames.size(), signal.Frames().size() - 2 - 3 - 6 - 27);
}

// Close to a marker, a frame can then be taken for a wrong one, which Reed-Solomon can't tell from the right one. With
// other losses, or in another place, it doesn't come to that.
TEST(NoFrameIsWrongWhenWholeBytesAreLost)
{
	constexpr double kRate = 6e6;
	constexpr double kCarrier = 20e3;
	constexpr size_t kBlockSamples = 65'536;
	struct Loss
	{
		unsigned seed = 0;
		double place = 0; // in frames
		size_t samples = 0;
	};
	for (const Loss& loss : {Loss{70744, 12.0156, 1193}, Loss{70970, 12.954, 288}, Loss{72549, 12.9542, 329},
			Loss{72780, 12.0048, 905}, Loss{5109, 12.97, 288}, Loss{5376, 12.97, 288}})
	{
		const AhrptSignal signal(24, loss.seed);
		const ChainSamples samples = signal.Samples(kRate, 6, kCarrier);
		const size_t place = PlaceInSamples(loss.place, kRate);
		FrameCollector output(signal); // checks the frames
		MetopAhrptDecodeThreads threads;
		MetopAhrptChain chain(ChainStream(kRate, kBlockSamples), threads, output);
		ChainFeeder feeder(chain, kRate, kBlockSamples, kCarrier);
		feeder.Send(std::span(samples).first(place));
		feeder.Send(std::span(samples).subspan(place + loss.samples));
		chain.Finish();
		CHECK(output.frames.size() >= signal.Frames().size() - 1);
	}
}

// As the RTL-SDR does
TEST(LossesThatAreReportedLateCountOnce)
{
	constexpr double kRate = 4e6;
	constexpr size_t kBlockSamples = 16'384;
	const AhrptSignal signal(420, 6);
	const ChainSamples samples = signal.Samples(kRate, 10);
	for (const double lostFrames : {0.45, 1.3, 2.6, 3.0, 4.4, 10.3})
	{
		FrameCollector output(signal);
		MetopAhrptDecodeThreads threads;
		MetopAhrptChain chain(ChainStream(kRate, kBlockSamples), threads, output);
		ChainFeeder feeder(chain, kRate, kBlockSamples, 0);
		const size_t first = PlaceInSamples(40.5, kRate);
		const size_t last = PlaceInSamples(40.5 + lostFrames, kRate);
		const size_t report = last + static_cast<size_t>(0.75 * kRate);
		feeder.Send(std::span(samples).first(first));
		feeder.Send(std::span(samples).subspan(last, report - last));
		// By the clock, it isn't known exactly
		chain.SamplesLost(last - first + static_cast<size_t>(0.5e-3 * kRate));
		feeder.Send(std::span(samples).subspan(report));
		chain.Finish();
		uint64_t counted = 0;
		for (const FrameCollector::Received& frame : output.frames)
			counted += frame.lostBefore;
		CHECK_EQUAL(counted, signal.Frames().size() - output.frames.size());
	}
}

TEST(SignalGoesOnAfterARetune)
{
	constexpr double kRate = 6e6;
	constexpr double kStep = 300e3;
	constexpr size_t kBlockSamples = 16'384;
	const AhrptSignal signal(80, 4);
	ChainSamples samples = signal.Samples(kRate, 10, 40e3);
	const size_t place = PlaceInSamples(33.5, kRate);
	for (size_t i = place; i < samples.size(); ++i)
	{
		const double turns = kStep / kRate * static_cast<double>(i);
		samples[i] *= std::polar(1.0f, static_cast<float>(2 * std::numbers::pi * (turns - std::floor(turns))));
	}
	FrameCollector output(signal);
	MetopAhrptDecodeThreads threads;
	MetopAhrptChain chain(ChainStream(kRate, kBlockSamples), threads, output);
	ChainFeeder feeder(chain, kRate, kBlockSamples, 40e3);
	feeder.Send(std::span(samples).first(place));
	feeder.offset += kStep;
	feeder.Send(std::span(samples).subspan(place));
	chain.Finish();
	CheckLosses(output.frames);
	CHECK(output.frames.size() >= signal.Frames().size() - 1);
}

TEST(FramesOverAJumpAreNotLost)
{
	constexpr double kRate = 6e6;
	constexpr size_t kBlockSamples = 16'384;
	const AhrptSignal signal(120, 5);
	const ChainSamples samples = signal.Samples(kRate, 10);
	FrameCollector output(signal);
	MetopAhrptDecodeThreads threads;
	MetopAhrptChain chain(ChainStream(kRate, kBlockSamples), threads, output);
	ChainFeeder feeder(chain, kRate, kBlockSamples, 0);
	const auto send = [&](double first, double last)
	{
		const size_t start = PlaceInSamples(first, kRate);
		feeder.Send(std::span(samples).subspan(start, PlaceInSamples(last, kRate) - start));
	};
	send(0, 40.5);
	chain.Jump();
	send(80.5, 118.5);
	chain.Jump(); // back
	send(2.5, 30.5);
	chain.Finish();
	std::vector<size_t> jumps;
	for (size_t i = 1; i < output.frames.size(); ++i)
	{
		CHECK_EQUAL(output.frames[i].lostBefore, 0u);
		if (output.frames[i].number != output.frames[i - 1].number + 1)
			jumps.push_back(output.frames[i].number);
	}
	CHECK(jumps == std::vector<size_t>({81, 3}));
	CHECK_EQUAL(output.frames.size(), size_t{40 + 37 + 27});
}

// The decode threads begin only when they may
static std::atomic<bool> areDecodersHeldUp = false;

static void HoldUpDecoders(std::string_view name, base::ThreadPriority)
{
	if (name.starts_with("ahrpt decode"))
		areDecodersHeldUp.wait(true);
}

TEST(WindowsAreThrownAwayWhenTheDecodersAreTooLate)
{
	constexpr double kRate = MetopAhrptDecoder::kSampleRate;
	constexpr size_t kBlockSamples = 65'536;
	const AhrptSignal signal(360, 6);
	const ChainSamples samples = signal.Samples(kRate, 10);
	areDecodersHeldUp = true;
	base::InstallThreadSetup(HoldUpDecoders);
	FrameCollector output(signal);
	MetopAhrptDecodeThreads threads;
	MetopAhrptChain chain(ChainStream(kRate, kBlockSamples), threads, output);
	ChainFeeder feeder(chain, kRate, kBlockSamples, 0);
	const std::span<const std::complex<float>> first = std::span(samples).first(PlaceInSamples(330, kRate));
	for (size_t i = 0; i < first.size(); i += kBlockSamples)
		feeder.SendBlock(first.subspan(i, std::min(kBlockSamples, first.size() - i)));
	CHECK(output.frames.empty());
	CHECK_EQUAL(chain.Health().gaps, 1u);
	CHECK_EQUAL(chain.Health().fill, 1.0f);
	constexpr double kWindowSeconds = 24 / AhrptSignal::kFrameRate;
	CHECK_NEAR(chain.Health().lostSeconds, 3 * kWindowSeconds, 0.001);
	CHECK_NEAR(chain.Health().longestGap, 3 * kWindowSeconds, 0.001);

	areDecodersHeldUp = false;
	areDecodersHeldUp.notify_all();
	base::InstallThreadSetup(nullptr);
	feeder.Send({});
	while (chain.Health().fill > 0)
		feeder.SendBlock({});
	feeder.Send(std::span(samples).subspan(first.size()));
	chain.Finish();
	CheckLosses(output.frames);
	CHECK_EQUAL(chain.Health().gaps, 1u);
	CHECK(output.frames.back().number == signal.Frames().size() - 1);
	// The outer frames of the lost windows are in the ones beside them
	CHECK_NEAR(static_cast<double>(output.frames.size()), 360 - 3 * 24, 9);
}

TEST(ChainCanCloseWhileWindowsAreDecoded)
{
	constexpr double kRate = MetopAhrptDecoder::kSampleRate;
	constexpr size_t kBlockSamples = 65'536;
	const AhrptSignal signal(200, 7);
	const ChainSamples samples = signal.Samples(kRate, 4);
	std::minstd_rand random;
	MetopAhrptDecodeThreads threads;
	for (int round = 0; round < (test::kHasSanitizer ? 6 : 30); ++round)
	{
		FrameCollector output(signal);
		MetopAhrptChain chain(ChainStream(kRate, kBlockSamples), threads, output);
		ChainFeeder feeder(chain, kRate, kBlockSamples, 0);
		const size_t end = random() % samples.size();
		for (size_t i = 0; i + kBlockSamples < end; i += kBlockSamples)
			feeder.SendBlock(std::span(samples).subspan(i, kBlockSamples));
		std::this_thread::sleep_for(std::chrono::microseconds(random() % 20'000));
		if (round % 3 == 0)
			chain.Finish();
	}
}

TEST(NoThreadOfTheChainAllocates)
{
	constexpr double kRate = 6e6;
	constexpr size_t kBlockSamples = 65'536;
	const AhrptSignal signal(150, 8);
	const ChainSamples samples = signal.Samples(kRate, 5, 10e3);
	FrameCollector output(signal);
	MetopAhrptDecodeThreads threads;
	MetopAhrptChain chain(ChainStream(kRate, kBlockSamples), threads, output);
	ChainFeeder feeder(chain, kRate, kBlockSamples, 10e3);
	// Until both threads have certainly started
	const size_t first = PlaceInSamples(70, kRate);
	feeder.Send(std::span(samples).first(first));
	while (chain.Health().fill > 0)
		feeder.SendBlock({});
	CHECK(output.windows >= 2);
	const uint64_t before = test::TotalAllocationCount();
	feeder.Send(std::span(samples).subspan(first, PlaceInSamples(100, kRate) - first));
	chain.SamplesLost(100);
	feeder.Send(std::span(samples).subspan(PlaceInSamples(100, kRate)));
	chain.Finish();
	CHECK_EQUAL(test::TotalAllocationCount(), before);
	CHECK(output.frames.size() > 140);
}
