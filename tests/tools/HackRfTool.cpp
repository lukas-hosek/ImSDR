// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Receives with a real HackRF and reports what was lost on the way. Never switches on the Bias-T.
#include "base/Thread.hpp"
#include "modules/ProcessingThread.hpp"
#include "modules/sources/hackrf/HackRfLibrary.hpp"
#include "modules/sources/hackrf/HackRfSource.hpp"
#include "platform/Threads.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

static double Seconds(Clock::duration duration)
{
	return std::chrono::duration<double>(duration).count();
}

// Counts what arrives, and looks at its level
class Counter final : public modules::IBlockProcessor
{
public:
	void ApplySettings() override {}
	void StreamStarted(const dsp::StreamInfo&) override {}
	void Process(const dsp::Block& block) override
	{
		sampleCount += static_cast<uint64_t>(block.SampleCount());
		flaggedCount += block.Info().samplesLost ? 1 : 0;
		retunedCount += block.Info().retuned ? 1 : 0;
		double power = 0;
		for (const std::complex<float> sample : block.Samples())
			power += std::norm(sample);
		level = 10 * std::log10(power / block.SampleCount() + 1e-12);
	}
	void SamplesLost(uint64_t count) override { lostCount += count; }
	void StreamEnded(dsp::RunEnd) override {}

	std::atomic<uint64_t> sampleCount = 0;
	std::atomic<uint64_t> lostCount = 0;
	std::atomic<int> flaggedCount = 0;
	std::atomic<int> retunedCount = 0;
	std::atomic<double> level = 0;
};

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: %s <seconds> [sample rate] [decimation] [retunes per second]\n", argv[0]);
		return 2;
	}
	const double seconds = std::atof(argv[1]);
	const double sampleRate = argc > 2 ? std::atof(argv[2]) : 20e6;
	const int decimation = argc > 3 ? std::atoi(argv[3]) : 1;
	const double retunesPerSecond = argc > 4 ? std::atof(argv[4]) : 0;

	base::InstallThreadSetup(platform::SetUpThread);
	const Clock::time_point begin = Clock::now();
	modules::HackRfControl control(std::make_unique<modules::HackRfLibrary>());
	std::printf("first look for devices: %.1f ms\n", Seconds(Clock::now() - begin) * 1000);
	if (control.Devices().empty())
	{
		std::fprintf(stderr, "no HackRF found\n");
		return 1;
	}

	Counter counter;
	modules::ProcessingThread consumer(counter, "counter");
	modules::HackRfSource source(control, control.Devices()[0].serialNumber);
	consumer.SetInput(&source.DspStream(), 500ms);
	source.SetSettings({.sampleRate = sampleRate, .decimation = decimation});
	source.Tune(96.6e6, {});

	const auto updateUntil = [&source](Clock::duration timeout, const auto& isDone)
	{
		const Clock::time_point start = Clock::now();
		while (!isDone() && Clock::now() - start < timeout)
		{
			source.Update();
			std::this_thread::sleep_for(5ms);
		}
		return Seconds(Clock::now() - start);
	};

	source.Start();
	const double startSeconds = updateUntil(5s, [&counter] { return counter.sampleCount > 0; });
	const Clock::time_point started = Clock::now();
	const uint64_t firstCount = counter.sampleCount;
	std::printf("%s: first samples after %.0f ms\n", source.GetStatus().device.CString(), startSeconds * 1000);

	float highestFill = 0;
	uint32_t shownGaps = 0;
	Clock::time_point nextRetune = started;
	updateUntil(std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds)), [&]
	{
		highestFill = std::max(highestFill, source.Health().fill);
		const modules::SourceStatus status = source.GetStatus();
		if (status.hardwareGaps != shownGaps)
		{
			std::printf("%8.1f s: %u hardware gaps, the longest %.3f ms\n", Seconds(Clock::now() - started),
				status.hardwareGaps, status.longestHardwareGap * 1000);
			shownGaps = status.hardwareGaps;
		}
		if (retunesPerSecond > 0 && Clock::now() >= nextRetune)
		{
			source.Tune(source.CenterFrequency() < 96.7e6 ? 96.8e6 : 96.6e6, {});
			nextRetune +=
				std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1 / retunesPerSecond));
		}
		return status.state != modules::SourceState::Running;
	});
	const double measured = Seconds(Clock::now() - started);
	const uint64_t received = counter.sampleCount - firstCount;
	const modules::SourceStatus status = source.GetStatus();

	std::printf("%.1f s: %llu samples, %.0f samples/s\n", measured, static_cast<unsigned long long>(received),
		static_cast<double>(received) / measured);
	std::printf("level %.1f dBFS, external clock: %s, retuned blocks: %d\n", counter.level.load(),
		source.Report().hasExternalClock ? "yes" : "no", counter.retunedCount.load());
	std::printf("hardware gaps: %u, blocks marked for them: %d, lost in our queues: %llu samples in %u gaps\n",
		status.hardwareGaps, counter.flaggedCount.load(), static_cast<unsigned long long>(counter.lostCount.load()),
		source.Health().gaps);
	std::printf("fullest raw queue: %.1f %%, error: \"%s\"\n", highestFill * 100, status.error.CString());

	source.Stop();
	const double stopSeconds = updateUntil(5s, [&source]
	{
		return source.GetStatus().state == modules::SourceState::Stopped;
	});
	std::printf("stopped after %.0f ms\n", stopSeconds * 1000);
	source.Close();
	consumer.Close();
	const double closeSeconds = updateUntil(5s, [&] { return source.IsClosed() && consumer.IsClosed(); });
	std::printf("closed after %.0f ms\n", closeSeconds * 1000);
	return status.hardwareGaps == 0 && counter.lostCount == 0 && status.error.IsEmpty() ? 0 : 1;
}
