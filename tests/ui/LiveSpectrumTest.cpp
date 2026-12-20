// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockStream.hpp"
#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "support/ImageReader.hpp"
#include "support/Test.hpp"
#include "ui/LiveSpectrum.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <thread>

namespace ui
{

constexpr int kSize = 1024;
constexpr int kBlockSamples = 5000;
constexpr double kRate = 1'000'000;

// Plays a tone into a LiveSpectrum, without any other thread
class LiveSpectrumTester final
{
public:
	LiveSpectrumTester()
	{
		spectrum.SetSettings({.transform = {.size = kSize, .lineRate = 100}, .averagedLines = 1});
		_stream.Add(spectrum.Reader());
	}

	void Begin()
	{
		_stream.BeginRun({.sampleRate = kRate, .maxBlockSamples = kBlockSamples}, _pool);
		_reservation.emplace(_pool.Reserve(1));
		_position = 0;
	}

	void End(dsp::RunEnd end)
	{
		_stream.EndRun(end);
		_stream.ReleaseRun();
		_reservation.reset();
	}

	// bin counts from the centre. Blocks fit together if they have the same phase, given in turns.
	void Publish(int bin, double phase = 0, dsp::BlockInfo info = {.centerFrequency = 100e6})
	{
		const base::Ref<dsp::Block> block = _pool.TryAcquire();
		info.firstSample = _position;
		_position += kBlockSamples;
		block->Prepare(info, dsp::SampleFormat::Cf32, kBlockSamples);
		const std::span<std::complex<float>> samples = block->WritableSamples();
		for (int index = 0; index < kBlockSamples; ++index)
		{
			const int64_t sample = static_cast<int64_t>(info.firstSample) + index;
			const double turns = phase + static_cast<double>(sample * bin % kSize) / kSize;
			samples[static_cast<size_t>(index)] = std::polar(1.0, 2 * std::numbers::pi * turns);
		}
		_stream.Publish(block);
	}

	// Leaves out a block
	void Skip() { _position += kBlockSamples; }

	// Until the GPU must be finished
	void Settle()
	{
		for (int round = 0; round < 100; ++round)
		{
			spectrum.Update();
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
	}

	// How much of the trace is outside of the tone
	double PowerBeside(int bin) const
	{
		double power = 0;
		for (int index = 0; index < kSize; ++index)
		{
			if (std::abs(index - kSize / 2 - bin) > 4)
				power += spectrum.Trace().power[static_cast<size_t>(index)];
		}
		return power;
	}

	// How many rows of the waterfall, from the newest on, have the tone here
	int WaterfallRowsAt(double frequency)
	{
		constexpr uint32_t kRows = 20;
		gpu::WaterfallView view{.width = 1, .height = kRows, .lowestFrequency = frequency - 500,
			.highestFrequency = frequency + 500, .minDb = -20, .maxDb = 0};
		view.colors.fill(0);
		view.colors.back() = 1;
		const gpu::Image image(_device, {1, kRows});
		spectrum.Waterfall().Draw(view, image);
		const std::vector<uint32_t> pixels = tests::ReadImage(_device, image, {1, kRows});
		return static_cast<int>(std::ranges::find(pixels, 0u) - pixels.begin());
	}

	bool IsPoolIdle() const { return _pool.IsIdle(); }

private:
	gpu::Instance _instance{{}, true};
	gpu::Device _device{_instance};
	dsp::BlockPool _pool{kBlockSamples * sizeof(std::complex<float>)};

public:
	LiveSpectrum spectrum{_device};

private:
	dsp::BlockStream _stream;
	std::optional<dsp::BlockPool::Reservation> _reservation;
	uint64_t _position = 0;
};

constexpr double kNothing = 1e-8; // the window's sidelobes

TEST(StreamBecomesTraceAndWaterfall)
{
	LiveSpectrumTester tester;
	CHECK(tester.spectrum.Trace().power.empty());
	tester.Begin();
	for (int block = 0; block < 8; ++block)
		tester.Publish(100);
	tester.Settle();
	CHECK(tester.spectrum.Trace().range == (gpu::SpectrumRange{.centerFrequency = 100e6, .sampleRate = kRate}));
	CHECK_NEAR(tester.spectrum.Trace().power[kSize / 2 + 100], 1, 1e-5);
	CHECK(tester.PowerBeside(100) < kNothing);
	CHECK_EQUAL(tester.spectrum.Waterfall().Version(), 4u);
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
	CHECK(tester.IsPoolIdle());
}

TEST(NoTransformReachesOverAnInterruption)
{
	LiveSpectrumTester tester;
	tester.Begin();
	// Each in the middle of a line: a block that the queue lost, a jump and samples that the hardware lost
	tester.Publish(100);
	tester.Skip();
	tester.Publish(100);
	tester.Settle();
	CHECK(tester.PowerBeside(100) < kNothing);
	double phase = 0;
	for (const dsp::BlockInfo& info : {dsp::BlockInfo{.centerFrequency = 100e6, .jumped = true},
			 dsp::BlockInfo{.centerFrequency = 100e6, .samplesLost = true}})
	{
		const uint64_t version = tester.spectrum.Waterfall().Version();
		tester.Publish(100, phase);
		phase += 0.3;
		tester.Publish(100, phase, info);
		tester.Settle();
		CHECK_EQUAL(tester.spectrum.Waterfall().Version(), version + 1);
		CHECK(tester.PowerBeside(100) < kNothing);
	}
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
}

// For transforms longer than a block
constexpr int kLongScale = 8;
static_assert(kLongScale * kSize > kBlockSamples);

TEST(FollowsADragWhoseBlocksAreTooShortForATransform)
{
	LiveSpectrumTester tester;
	tester.spectrum.SetSettings({.transform = {.size = kLongScale * kSize, .lineRate = 100}, .averagedLines = 1});
	tester.Begin();
	constexpr int kBlocks = 9;
	for (int block = 0; block < kBlocks; ++block)
		tester.Publish(100, 0, {.centerFrequency = 100e6 + 1000 * block, .retuned = block > 0});
	tester.Settle();
	// A line has two blocks. The last one isn't over, and the one before ended together with the last line.
	CHECK_EQUAL(tester.spectrum.Waterfall().Version(), 4u);
	CHECK_EQUAL(tester.spectrum.Trace().range.centerFrequency, 100e6 + 1000 * (kBlocks - 3));
	CHECK_NEAR(tester.spectrum.Trace().power[kLongScale * (kSize / 2 + 100)], 1, 1e-5);
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
	CHECK(tester.IsPoolIdle());
}

TEST(GoesOnWithTheNextRun)
{
	LiveSpectrumTester tester;
	for (int run = 0; run < 3; ++run)
	{
		// In the second run, this ends a line that began in the first one, but has only the samples of this one
		tester.Begin();
		tester.Publish(100);
		tester.Settle();
		CHECK(run == 0 || tester.PowerBeside(100) < kNothing);
		tester.Publish(100);
		tester.Publish(100);
		tester.End(dsp::RunEnd::Restarting);
		tester.Settle();
		CHECK_NEAR(tester.spectrum.Trace().power[kSize / 2 + 100], 1, 1e-5);
		CHECK(tester.IsPoolIdle());
	}
	CHECK_EQUAL(tester.spectrum.Waterfall().Version(), 4u);
}

TEST(TheTailOfARunIsNotTheFirstLineOfTheNext)
{
	LiveSpectrumTester tester;
	tester.spectrum.SetSettings({.transform = {.size = kLongScale * kSize, .lineRate = 100}, .averagedLines = 1});
	// Too short for a transform, and stopped in the middle of a line
	tester.Begin();
	tester.Publish(100);
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
	// The first line ends with its first block, before there is a transform
	tester.Begin();
	for (int block = 0; block < 3; ++block)
		tester.Publish(-50, 0, {.centerFrequency = 200e6});
	tester.Settle();
	CHECK_EQUAL(tester.spectrum.Waterfall().Version(), 1u);
	CHECK_EQUAL(tester.spectrum.Trace().range.centerFrequency, 200e6);
	CHECK_NEAR(tester.spectrum.Trace().power[kLongScale * (kSize / 2 - 50)], 1, 1e-5);
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
	CHECK(tester.IsPoolIdle());
}

TEST(NewSettingsInTheMiddleOfARun)
{
	LiveSpectrumTester tester;
	tester.Begin();
	for (int block = 0; block < 4; ++block)
		tester.Publish(100);
	tester.spectrum.Update();
	tester.spectrum.SetSettings(
		{.transform = {.size = 4 * kSize, .lineRate = 50}, .averagedLines = 2, .linesPerRow = 2});
	for (int block = 0; block < 12; ++block)
		tester.Publish(100);
	tester.Settle();
	CHECK_EQUAL(tester.spectrum.Trace().power.size(), 4u * kSize);
	CHECK_NEAR(tester.spectrum.Trace().power[4 * (kSize / 2 + 100)], 1, 1e-5);
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
}

using Mixing = dsp::Converter::Mixing;

static const engine::SourceId kSdr = {"sdr", "1"};
constexpr double kTone = 100 * kRate / kSize; // Hz from the centre, if it is in bin 100

static double TraceCenter(const LiveSpectrumTester& tester)
{
	return tester.spectrum.Trace().range.centerFrequency;
}

TEST(AnotherLoMovesTheLabelsOnly)
{
	LiveSpectrumTester tester;
	tester.spectrum.SetSource(kSdr, {});
	tester.Begin();
	for (int block = 0; block < 4; ++block)
		tester.Publish(100);
	tester.Settle();
	CHECK_EQUAL(TraceCenter(tester), 100e6);
	CHECK_EQUAL(tester.WaterfallRowsAt(100e6 + kTone), 2);

	const dsp::Converter lnb = {Mixing::SdrPlusLo, 9750e6};
	const uint64_t version = tester.spectrum.Waterfall().Version();
	tester.spectrum.SetSource(kSdr, {});
	CHECK_EQUAL(tester.spectrum.Waterfall().Version(), version);
	tester.spectrum.SetSource(kSdr, lnb);
	CHECK(tester.spectrum.Waterfall().Version() != version);
	CHECK_EQUAL(TraceCenter(tester), 9850e6);
	CHECK_EQUAL(tester.WaterfallRowsAt(9850e6 + kTone), 2);
	CHECK_EQUAL(tester.WaterfallRowsAt(100e6 + kTone), 0);

	// The first blocks are still from before the change. The tone goes on as if nothing had happened.
	for (int block = 0; block < 3; ++block)
		tester.Publish(100);
	tester.Publish(100, 0, {.centerFrequency = 9850e6, .converter = lnb});
	tester.Settle();
	CHECK_EQUAL(TraceCenter(tester), 9850e6);
	CHECK(tester.PowerBeside(100) < kNothing);
	CHECK_EQUAL(tester.WaterfallRowsAt(9850e6 + kTone), 4);

	tester.spectrum.SetSource(kSdr, {Mixing::SdrMinusLo, 125e6});
	CHECK_EQUAL(TraceCenter(tester), -25e6);
	CHECK_EQUAL(tester.WaterfallRowsAt(-25e6 + kTone), 4);
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
}

TEST(MirroringConverterStartsWithAnEmptyPicture)
{
	LiveSpectrumTester tester;
	tester.spectrum.SetSource(kSdr, {});
	tester.Begin();
	for (int block = 0; block < 4; ++block)
		tester.Publish(100);
	tester.Settle();
	tester.Publish(100);

	// Through this one, the tuner's 100 MHz are called 100 MHz as well
	const dsp::Converter mirroring = {Mixing::LoMinusSdr, 200e6};
	tester.spectrum.SetSource(kSdr, mirroring);
	CHECK(tester.spectrum.Trace().power.empty());
	CHECK_EQUAL(tester.WaterfallRowsAt(100e6 + kTone), 0);
	tester.Publish(100);
	tester.Settle();
	CHECK(tester.spectrum.Trace().power.empty());

	for (int block = 0; block < 4; ++block)
		tester.Publish(-100, 0, {.centerFrequency = 100e6, .converter = mirroring});
	tester.Settle();
	CHECK_EQUAL(TraceCenter(tester), 100e6);
	CHECK(tester.PowerBeside(-100) < kNothing);
	CHECK_EQUAL(tester.WaterfallRowsAt(100e6 - kTone), 2);
	CHECK_EQUAL(tester.WaterfallRowsAt(100e6 + kTone), 0);

	// Another LO above the RF only changes the labels
	tester.spectrum.SetSource(kSdr, {Mixing::LoMinusSdr, 500e6});
	CHECK_EQUAL(TraceCenter(tester), 400e6);
	CHECK_EQUAL(tester.WaterfallRowsAt(400e6 - kTone), 2);
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
}

TEST(AnotherSourceStartsWithAnEmptyPicture)
{
	LiveSpectrumTester tester;
	tester.Begin();
	for (int block = 0; block < 4; ++block)
		tester.Publish(100);
	tester.Settle();
	// Not the first time, when it only says what it is
	tester.spectrum.SetSource(kSdr, {});
	CHECK_EQUAL(tester.WaterfallRowsAt(100e6 + kTone), 2);
	for (int block = 0; block < 4; ++block)
		tester.Publish(100);
	// Now the GPU works on them
	tester.spectrum.Update();
	tester.Publish(100);
	tester.Publish(100);

	const uint64_t version = tester.spectrum.Waterfall().Version();
	tester.spectrum.SetSource({"player", ""}, {});
	CHECK(tester.spectrum.Waterfall().Version() != version);
	CHECK(tester.spectrum.Trace().power.empty());
	CHECK_EQUAL(tester.WaterfallRowsAt(100e6 + kTone), 0);
	// Those that are still on their way are from the old one
	tester.Settle();
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
	CHECK(tester.spectrum.Trace().power.empty());
	CHECK(tester.IsPoolIdle());

	tester.Begin();
	for (int block = 0; block < 4; ++block)
		tester.Publish(100);
	tester.Settle();
	CHECK_EQUAL(tester.WaterfallRowsAt(100e6 + kTone), 2);
	tester.End(dsp::RunEnd::Stopped);
	tester.Settle();
}

} // namespace ui
