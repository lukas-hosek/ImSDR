// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Measures how much of a CPU core each DSP routine needs at the HackRF's highest rate. Run by hand, not by CTest.

#include "base/AlignedBuffer.hpp"
#include "dsp/DcBlock.hpp"
#include "dsp/HalfbandDecimator.hpp"
#include "dsp/Resampler.hpp"
#include "dsp/SampleConversion.hpp"
#include "dsp/SignalLevel.hpp"
#include "modules/demods/radio/RadioChain.hpp"

#include <chrono>
#include <complex>
#include <cstdio>
#include <format>
#include <random>

namespace tools
{

using Complex = std::complex<float>;

constexpr double kSampleRate = 20e6;
constexpr int kBlockSamples = 131'072; // one USB transfer

template <class Process>
void Measure(const char* name, double sampleRate, int samplesPerCall, Process&& process)
{
	using Clock = std::chrono::steady_clock;
	constexpr auto kDuration = std::chrono::milliseconds(300);
	process(); // warms up the caches
	const Clock::time_point start = Clock::now();
	int callCount = 0;
	while (Clock::now() - start < kDuration)
	{
		process();
		++callCount;
	}
	const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
	const double samplesPerSecond = static_cast<double>(callCount) * samplesPerCall / seconds;
	std::printf("%-32s %8.0f MS/s %8.2f %% of a core\n", name, samplesPerSecond / 1e6,
		100 * sampleRate / samplesPerSecond);
}

static void MeasureFrontEnd()
{
	base::AlignedBuffer<std::byte> raw(2 * kBlockSamples);
	std::minstd_rand random;
	for (std::byte& value : raw.Span())
		value = static_cast<std::byte>(random());
	base::AlignedBuffer<Complex> samples(kBlockSamples);
	base::AlignedBuffer<Complex> output(kBlockSamples);
	const auto convert = [&] { dsp::ConvertToFloat(raw.Span(), dsp::SampleFormat::Ci8, false, samples.Span()); };
	convert();

	Measure("ci8 to cf32", kSampleRate, kBlockSamples, convert);
	Measure("level", kSampleRate, kBlockSamples, [&] { dsp::MeasureLevel(samples.Span()); });
	dsp::DcBlock dcBlock(kSampleRate);
	Measure("DC block", kSampleRate, kBlockSamples, [&] { dcBlock.Process(samples.Span()); });
	for (const int factor : {2, 16})
	{
		dsp::HalfbandCascade cascade(factor, kBlockSamples);
		Measure(factor == 2 ? "decimation by 2" : "decimation by 16", kSampleRate, kBlockSamples,
			[&] { cascade.Process(samples.Span(), output.Data()); });
	}
}

static void MeasureAudio()
{
	constexpr int kAudioSamples = 4800;
	base::AlignedBuffer<Complex> samples(kAudioSamples);
	dsp::Resampler resampler(48'000, 48'000, 20'000, kAudioSamples);
	resampler.SetCorrection(1.0001);
	base::AlignedBuffer<Complex> output(static_cast<size_t>(resampler.MaxOutputSamples()));
	Measure("audio resampler", 48'000, kAudioSamples, [&] { resampler.Process(samples.Span(), output.Data()); });
}

// Everything from the DSP stream to the audio
static void MeasureRadio()
{
	base::AlignedBuffer<Complex> samples(kBlockSamples);
	std::minstd_rand random;
	for (Complex& sample : samples.Span())
		sample = {static_cast<float>(random()) / 4e9f, static_cast<float>(random()) / 4e9f};
	dsp::DownConverter downConverter(kSampleRate, dsp::WfmDemodulator::kChannelRate, 140'000, kBlockSamples);
	downConverter.SetCenter(1e6);
	base::AlignedBuffer<Complex> channel(static_cast<size_t>(downConverter.MaxOutputSamples()));
	Measure("radio: cutting out its channel", kSampleRate, kBlockSamples,
		[&] { downConverter.Process(samples.Span(), channel.Data()); });

	for (const modules::RadioMode mode : modules::kRadioModes)
	{
		modules::RadioChain radio({.sampleRate = kSampleRate, .maxBlockSamples = kBlockSamples});
		const modules::RadioSettings settings = {.mode = mode};
		Measure(std::format("radio: {}, all together", modules::ModeName(mode)).c_str(), kSampleRate, kBlockSamples,
			[&] { radio.Process(samples.Span(), 1e6, settings); });
	}
}

} // namespace tools

int main()
{
	tools::MeasureFrontEnd();
	tools::MeasureRadio();
	tools::MeasureAudio();
}
