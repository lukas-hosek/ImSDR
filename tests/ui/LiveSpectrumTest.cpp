// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockStream.hpp"
#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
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

TEST(GoesOnWithTheNextRun)
{
	LiveSpectrumTester tester;
	for (int run = 0; run < 3; ++run)
	{
		// In the second run, this ends a line that began in the first one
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

} // namespace ui
