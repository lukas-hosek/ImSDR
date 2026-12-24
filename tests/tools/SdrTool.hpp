// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Thread.hpp"
#include "modules/ProcessingThread.hpp"
#include "modules/sources/sdr/SdrSource.hpp"
#include "platform/Threads.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <span>
#include <string>
#include <thread>
#include <vector>

// What the tools have in common that receive with a real SDR and report what was lost on the way
namespace tools
{

using Clock = std::chrono::steady_clock;

inline double Seconds(Clock::duration duration)
{
	return std::chrono::duration<double>(duration).count();
}

inline Clock::duration FromSeconds(double seconds)
{
	return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
}

// Counts what arrives, looks at its level, and keeps the beginning
class StreamCounter final : public modules::IBlockProcessor
{
public:
	explicit StreamCounter(size_t keptSamples) { _kept.reserve(keptSamples); }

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
		const size_t missing = _kept.capacity() - _kept.size();
		const auto samples = block.Samples().first(std::min(missing, block.Samples().size()));
		_kept.insert(_kept.end(), samples.begin(), samples.end());
	}
	void SamplesLost(uint64_t count) override { lostCount += count; }
	void StreamEnded(dsp::RunEnd) override {}

	std::span<const std::complex<float>> Kept() const { return _kept; } // once the thread is closed

	std::atomic<uint64_t> sampleCount = 0;
	std::atomic<uint64_t> lostCount = 0;
	std::atomic<int> flaggedCount = 0;
	std::atomic<int> retunedCount = 0;
	std::atomic<double> level = 0;

private:
	std::vector<std::complex<float>> _kept;
};

struct SdrToolOptions
{
	double seconds = 10;
	double frequency = 96.6e6; // Hz
	double retunesPerSecond = 0; // to a frequency 200 kHz higher, and back
	std::string file; // gets the first second of the DSP stream, as cf32. Empty: none.
};

template <class Source>
void UpdateUntil(Source& source, Clock::duration timeout, const auto& isDone)
{
	const Clock::time_point start = Clock::now();
	while (!isDone() && Clock::now() - start < timeout)
	{
		source.Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
}

// Returns the program's exit code: 0 if nothing was lost
template <class Source>
int ReceiveAndReport(Source& source, const SdrToolOptions& options)
{
	using namespace std::chrono_literals;
	StreamCounter counter(options.file.empty() ? 0 : static_cast<size_t>(source.SampleRate()));
	modules::ProcessingThread consumer(counter, "counter");
	consumer.SetInput(&source.DspStream(), 500ms);
	source.Tune(options.frequency, {});

	source.Start();
	const Clock::time_point start = Clock::now();
	UpdateUntil(source, 30s, [&]
	{
		return source.GetStatus().state == modules::SourceState::Running && counter.sampleCount > 0;
	});
	const Clock::time_point started = Clock::now();
	const uint64_t firstCount = counter.sampleCount;
	std::printf("%s: first samples after %.0f ms\n", source.GetStatus().device.CString(),
		Seconds(started - start) * 1000);

	float highestFill = 0;
	uint32_t shownGaps = 0;
	Clock::time_point nextRetune = started;
	UpdateUntil(source, FromSeconds(options.seconds), [&]
	{
		highestFill = std::max(highestFill, source.Health().fill);
		const modules::SourceStatus status = source.GetStatus();
		if (status.hardwareGaps != shownGaps)
		{
			std::printf("%8.1f s: %u hardware gaps, the longest %.3f ms\n", Seconds(Clock::now() - started),
				status.hardwareGaps, status.longestHardwareGap * 1000);
			shownGaps = status.hardwareGaps;
		}
		if (options.retunesPerSecond > 0 && Clock::now() >= nextRetune)
		{
			const bool isAtFirst = source.CenterFrequency() == options.frequency;
			source.Tune(options.frequency + (isAtFirst ? 200e3 : 0), {});
			nextRetune += FromSeconds(1 / options.retunesPerSecond);
		}
		return status.state != modules::SourceState::Running;
	});
	const double measured = Seconds(Clock::now() - started);
	const uint64_t received = counter.sampleCount - firstCount;
	const modules::SourceStatus status = source.GetStatus();

	const dsp::SignalLevel& adc = source.AdcLevel();
	std::printf("%.1f s: %llu samples, %.0f samples/s\n", measured, static_cast<unsigned long long>(received),
		static_cast<double>(received) / measured);
	std::printf("level %.1f dBFS, at the converter %.1f dBFS with a peak of %.1f dBFS, retuned blocks: %d\n",
		counter.level.load(), 10 * std::log10(adc.power), 20 * std::log10(adc.peak), counter.retunedCount.load());
	std::printf("hardware gaps: %u, blocks marked for them: %d, missing in the stream: %llu samples in %u gaps\n",
		status.hardwareGaps, counter.flaggedCount.load(), static_cast<unsigned long long>(counter.lostCount.load()),
		source.Health().gaps);
	std::printf("fullest raw queue: %.1f %%, error: \"%s\"\n", highestFill * 100, status.error.CString());

	const Clock::time_point stopping = Clock::now();
	source.Stop();
	UpdateUntil(source, 30s, [&source] { return source.GetStatus().state == modules::SourceState::Stopped; });
	std::printf("stopped after %.0f ms\n", Seconds(Clock::now() - stopping) * 1000);
	const Clock::time_point closing = Clock::now();
	source.Close();
	consumer.Close();
	UpdateUntil(source, 30s, [&] { return source.IsClosed() && consumer.IsClosed(); });
	std::printf("closed after %.0f ms\n", Seconds(Clock::now() - closing) * 1000);

	if (!options.file.empty())
	{
		const std::span<const std::byte> bytes = std::as_bytes(counter.Kept());
		std::ofstream(options.file, std::ios::binary)
			.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}
	return received > 0 && status.hardwareGaps == 0 && counter.lostCount == 0 && status.error.IsEmpty() ? 0 : 1;
}

// The first device, or nothing
template <class Control>
std::string FindDevice(const Control& control, Clock::time_point begin)
{
	std::printf("first look for devices: %.1f ms\n", Seconds(Clock::now() - begin) * 1000);
	const std::vector<modules::SdrListing> devices = control.Devices();
	if (devices.empty())
		std::fprintf(stderr, "no device found\n");
	return devices.empty() ? "" : devices[0].serialNumber;
}

// A number from the command line
inline double NumberOr(int argc, char** argv, int index, double missing)
{
	return argc > index ? std::atof(argv[index]) : missing;
}

} // namespace tools
