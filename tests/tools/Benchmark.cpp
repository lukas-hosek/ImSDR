// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Measures how much of a CPU core each DSP routine needs at the HackRF's highest rate, and what the GPU needs for its
// part. Run by hand, not by CTest.

#include "base/AlignedBuffer.hpp"
#include "bitstream/CcsdsFrameDecoder.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "bitstream/Randomizer.hpp"
#include "bitstream/ReedSolomon.hpp"
#include "bitstream/ViterbiDecoder.hpp"
#include "dsp/BandFilter.hpp"
#include "dsp/CarrierSearch.hpp"
#include "dsp/DcBlock.hpp"
#include "dsp/Decimator.hpp"
#include "dsp/Fft.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/Interpolator.hpp"
#include "dsp/IqBalancer.hpp"
#include "dsp/IqImbalanceEstimator.hpp"
#include "dsp/MarkerCorrelator.hpp"
#include "dsp/MarkerPath.hpp"
#include "dsp/NoiseBlanker.hpp"
#include "dsp/PatternSuppressor.hpp"
#include "dsp/PeakFilter.hpp"
#include "dsp/PhaseTracker.hpp"
#include "dsp/PowerNormalizer.hpp"
#include "dsp/RdsDecoder.hpp"
#include "dsp/RdsDemodulator.hpp"
#include "dsp/RealToIqConverter12Bit.hpp"
#include "dsp/Resampler.hpp"
#include "dsp/SampleConversion.hpp"
#include "dsp/SignalLevel.hpp"
#include "dsp/SpectralFilter.hpp"
#include "dsp/StereoDecoder.hpp"
#include "dsp/SymbolEqualizer.hpp"
#include "dsp/ToneSquelch.hpp"
#include "gpu/Constellation.hpp"
#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "gpu/SpectrumAnalyzer.hpp"
#include "gpu/Waterfall.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"
#include "modules/demods/radio/RadioChain.hpp"
#include "support/AhrptSignal.hpp"
#include "support/ImageReader.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <complex>
#include <cstdio>
#include <format>
#include <memory>
#include <numbers>
#include <random>
#include <span>
#include <string_view>
#include <vector>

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
	std::printf("%-32s %8.0f MS/s %10.2f us each %8.2f %% of a core\n", name, samplesPerSecond / 1e6,
		1e6 * seconds / callCount, 100 * sampleRate / samplesPerSecond);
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
	base::AlignedBuffer<int16_t> components(2 * kBlockSamples);
	Measure("cf32 to ci16", kSampleRate, kBlockSamples,
		[&] { dsp::ConvertToCi16(samples.Span(), 16384, components.Span()); });
	base::AlignedBuffer<std::byte> swapped(raw.Span().size());
	Measure("I and Q of ci8 swapped", kSampleRate, kBlockSamples,
		[&] { dsp::SwapIq(raw.Span(), dsp::SampleFormat::Ci8, swapped.Span()); });
	dsp::DcBlock dcBlock(kSampleRate);
	Measure("DC block", kSampleRate, kBlockSamples, [&] { dcBlock.Process(samples.Span()); });
	dsp::IqImbalanceEstimator estimator(kSampleRate);
	Measure("IQ balancer: its estimate", kSampleRate, kBlockSamples, [&] { estimator.Add(samples.Span()); });
	dsp::IqBalancer balancer(kSampleRate);
	Measure("IQ balancer, all together", kSampleRate, kBlockSamples, [&] { balancer.Process(samples.Span()); });
	dsp::Fft fft(1024);
	Measure("FFT of 1024 samples", kSampleRate, 1024,
		[&]
		{
			std::copy_n(samples.Data(), fft.Size(), output.Data());
			fft.Forward(output.Span().first(fft.Size()));
		});
	dsp::FrequencyShifter shifter(kSampleRate);
	shifter.SetShift(-1e6);
	Measure("frequency shift", kSampleRate, kBlockSamples,
		[&] { shifter.Process(samples.Span(), samples.Data()); });
	for (const int factor : {2, 16})
	{
		dsp::Decimator decimator(kSampleRate, factor, 0.45 * kSampleRate / factor);
		Measure(std::format("decimation by {}", factor).c_str(), kSampleRate, kBlockSamples,
			[&] { decimator.Process(samples.Span(), output.Data()); });
		decimator.SetShift(-1e6);
		Measure(std::format("decimation by {} with a shift", factor).c_str(), kSampleRate, kBlockSamples,
			[&] { decimator.Process(samples.Span(), output.Data()); });
	}
}

// What a receiver needs that delivers real samples: 20 million a second for a span of 10 MHz, as the Airspy R2
static void MeasureRealSamples()
{
	base::AlignedBuffer<int16_t> samples(kBlockSamples);
	std::minstd_rand random;
	for (int16_t& sample : samples.Span())
		sample = static_cast<int16_t>(random());
	base::AlignedBuffer<int16_t> components(kBlockSamples);
	dsp::RealToIqConverter12Bit converter;
	base::AlignedBuffer<std::byte> packed(kBlockSamples / 2 * 3);
	for (std::byte& value : packed.Span())
		value = static_cast<std::byte>(random());
	Measure("real samples unpacked, and level", kSampleRate, kBlockSamples,
		[&] { dsp::UnpackRealSamples(packed.Span(), samples.Span()); });
	Measure("real samples to IQ", kSampleRate, kBlockSamples,
		[&] { converter.Process(samples.Span(), components.Data()); });
	dsp::PatternSuppressor suppressor;
	suppressor.Reset(kSampleRate / 2);
	Measure("their IQ without a pattern", kSampleRate, kBlockSamples,
		[&] { suppressor.Process(components.Span()); });
	Measure("level of real samples", kSampleRate, kBlockSamples, [&] { dsp::MeasureLevel(samples.Span()); });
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

	for (const int width : {500'000, 8'000'000})
	{
		dsp::DownConverter slicer(kSampleRate, width, 0.45 * width, kBlockSamples);
		slicer.SetCenter(1e6);
		base::AlignedBuffer<Complex> slice(static_cast<size_t>(slicer.MaxOutputSamples()));
		Measure(std::format("recorder: cutting out a slice of {} kHz", width / 1000).c_str(), kSampleRate,
			kBlockSamples, [&] { slicer.Process(samples.Span(), slice.Data()); });
	}

	for (const modules::RadioMode mode : modules::kRadioModes)
	{
		modules::RadioChain radio({.sampleRate = kSampleRate, .maxBlockSamples = kBlockSamples});
		const modules::RadioSettings settings = {.mode = mode};
		Measure(std::format("radio: {}, all together", modules::ModeName(mode)).c_str(), kSampleRate, kBlockSamples,
			[&] { radio.Process(samples.Span(), 1e6, settings); });
	}
}

// What a narrow channel needs against noise and interference, at the audio's rate
static void MeasureNoiseFilters()
{
	constexpr double kRate = 48'000;
	constexpr int kSamples = 4'800;
	base::AlignedBuffer<Complex> channel(kSamples);
	std::minstd_rand random;
	for (Complex& sample : channel.Span())
		sample = {static_cast<float>(random()) / 4e9f, static_cast<float>(random()) / 4e9f};
	base::AlignedBuffer<Complex> work(kSamples);
	const auto measure = [&](const char* name, auto&& process)
	{
		Measure(name, kRate, kSamples, [&]
		{
			std::ranges::copy(channel.Span(), work.Data());
			process(work.Span());
		});
	};

	// The longest one is that of CW and of NFM's audio
	for (const double transition : {300.0, 100.0})
	{
		dsp::BandFilter filter(kRate, transition);
		filter.SetEdges(-3'000, 3'000);
		measure(std::format("band filter, {} Hz wide edges", transition).c_str(),
			[&](std::span<Complex> samples) { filter.Process(samples); });
	}
	dsp::NoiseBlanker blanker(kRate);
	measure("noise blanker", [&](std::span<Complex> samples) { blanker.Process(samples); });
	dsp::SpectralFilter spectral(kRate);
	spectral.SetNotch(true);
	spectral.SetNoiseReduction(dsp::NoiseReductionStrength{2, -20});
	measure("notch and noise reduction", [&](std::span<Complex> samples) { spectral.Process(samples); });
	dsp::PeakFilter peak(kRate);
	measure("CW peak filter", [&](std::span<Complex> samples) { peak.Process(samples); });

	base::AlignedBuffer<float> audio(kSamples);
	for (float& sample : audio.Span())
		sample = static_cast<float>(random()) / 4e9f;
	dsp::ToneSquelch toneSquelch(kRate, kSamples);
	toneSquelch.SetTone(0);
	Measure("tone squelch", kRate, kSamples, [&] { toneSquelch.Process(audio.Span()); });
}

// What only a broadcast station needs, while it sends stereo
static void MeasureBroadcast()
{
	constexpr double kMultiplexRate = dsp::WfmDemodulator::kChannelRate;
	// 10 ms, a whole number of periods of the pilot, so that the block may repeat
	constexpr int kMultiplexSamples = 3'840;
	base::AlignedBuffer<float> multiplex(kMultiplexSamples);
	for (int i = 0; i < kMultiplexSamples; ++i)
	{
		const double time = i / kMultiplexRate;
		const double pilot = 2 * std::numbers::pi * 19'000 * time;
		const double left = std::sin(2 * std::numbers::pi * 1'000 * time);
		multiplex.Span()[static_cast<size_t>(i)] = static_cast<float>(0.4 * left * (1 + std::sin(2 * pilot))
			+ 0.09 * std::sin(pilot) + 0.05 * std::sin(3 * pilot));
	}
	base::AlignedBuffer<Complex> channels(kMultiplexSamples);
	dsp::StereoDecoder stereo(kMultiplexRate);
	Measure("stereo decoder, in stereo", kMultiplexRate, kMultiplexSamples,
		[&] { stereo.Process(multiplex.Span(), channels.Data()); });
	if (!stereo.IsStereo())
		std::printf("  but it didn't find the pilot tone, so it measured mono\n");

	dsp::RdsDemodulator rdsDemodulator(kMultiplexRate, kMultiplexSamples);
	dsp::RdsDecoder rdsDecoder;
	Measure("RDS", kMultiplexRate, kMultiplexSamples,
		[&] { rdsDecoder.Process(rdsDemodulator.Process(multiplex.Span())); });
}

// What finds the frames in a window of 33 of Metop's AHRPT, and makes symbols of them. The data doesn't matter: noise
// takes as long as a signal.
static void MeasureMarkersAndSymbols()
{
	constexpr double kRate = 14e6 / 3; // two samples for each symbol
	constexpr double kFrameSamples = 8192 * 4 / 3.0;
	constexpr int kSamples = static_cast<int>(33 * kFrameSamples);
	std::minstd_rand random;
	std::normal_distribution<float> noise(0, std::sqrt(0.5f));
	base::AlignedBuffer<Complex> samples(kSamples);
	for (Complex& sample : samples.Span())
		sample = {noise(random), noise(random)};

	base::AlignedBuffer<Complex> faded(kSamples);
	dsp::PowerNormalizer normalizer(85, kSamples);
	Measure("power normalizer", kRate, kSamples,
		[&]
		{
			std::ranges::copy(samples.Span(), faded.Data());
			normalizer.Process(faded.Span());
		});
	dsp::CarrierSearch search(4, 0.0536, 4'096);
	Measure("carrier search in a window", kRate, kSamples, [&] { search.Find(samples.Span()); });
	const std::vector<dsp::MarkerCorrelator::Pattern> patterns(3, dsp::MarkerCorrelator::Pattern(18, {1, -1}));
	dsp::MarkerCorrelator correlator(patterns, 3.5f);
	base::AlignedBuffer<float> scores(3 * kSamples);
	Measure("correlation with three markers", kRate, kSamples,
		[&] { correlator.Score(samples.Span(), scores.Span()); });
	dsp::MarkerPath path({.frameSamples = kFrameSamples, .offsets = {0, 4 / 3.0, 8 / 3.0}, .patternStep = 2}, kSamples);
	std::span<dsp::MarkerPath::Marker> markers;
	Measure("path of the markers", kRate, kSamples, [&] { markers = path.Find(scores.Span()); });
	Measure("stretches of the markers", kRate, kSamples, [&] { path.FindStretches(markers); });

	const dsp::Interpolator interpolator(16);
	base::AlignedBuffer<Complex> onTime(kSamples - 1);
	Measure("interpolator", kRate, kSamples, [&] { interpolator.Read(samples.Span(), 0.5, 1 - 5e-6, onTime.Span()); });
	dsp::SymbolEqualizer equalizer(6);
	base::AlignedBuffer<Complex> symbols(kSamples / 2);
	Measure("equalizer, once", kRate, kSamples, [&] { equalizer.Equalize(onTime.Span(), symbols.Span()); });
	Measure("equalizer, samples to learn from", kRate, kSamples, [&] { equalizer.AddSamples(onTime.Span()); });
	Measure("equalizer, a round of learning", kRate, kSamples,
		[&]
		{
			equalizer.AddSymbols(onTime.Span(), symbols.Span());
			equalizer.Learn();
		});
	dsp::PhaseTracker tracker(4, 64, 4, kSamples / 2);
	Measure("phase tracker", kRate, kSamples,
		[&]
		{
			tracker.Measure(symbols.Span(), {});
			tracker.TurnBack(symbols.Span());
		});
	Measure("phase tracker, deciding", kRate, kSamples,
		[&]
		{
			tracker.Measure(symbols.Span(), {});
			tracker.Decide(symbols.Span());
		});
}

// The codes of a satellite's frames, at the rate of Metop's AHRPT: 427 frames in a second, with four codewords each
static void MeasureBitstream()
{
	constexpr size_t kFrameBytes = 1024;
	constexpr double kBitRate = 3.5e6;
	constexpr std::array<bitstream::ConvolutionalCode::Places, 3> kPlaces = {{{0, 1}, {-1, 3}, {2, -1}}};
	const bitstream::ConvolutionalCode code(0171, 0133, kPlaces);
	std::minstd_rand random;
	base::AlignedBuffer<uint8_t> frame(kFrameBytes);
	for (uint8_t& byte : frame.Span())
		byte = static_cast<uint8_t>(random() >> 8);
	base::AlignedBuffer<uint8_t> first(kFrameBytes);
	base::AlignedBuffer<uint8_t> second(kFrameBytes);
	Measure("convolutional code of a frame", kBitRate, 8 * kFrameBytes,
		[&] { code.Encode(frame.Span(), 0, first.Span(), second.Span()); });

	std::normal_distribution<float> noise(0, 70); // near the limit of the code
	base::AlignedBuffer<int16_t> received((8 * kFrameBytes + 2) / 3 * 4);
	for (int16_t& soft : received.Span())
		soft = static_cast<int16_t>(std::clamp(128 + noise(random), -511.0f, 511.0f));
	base::AlignedBuffer<int16_t> firstSoft(8 * kFrameBytes);
	base::AlignedBuffer<int16_t> secondSoft(8 * kFrameBytes);
	Measure("depuncturing a frame", kBitRate, 8 * kFrameBytes,
		[&] { code.Depuncture(received.Span(), 0, firstSoft.Span(), secondSoft.Span()); });
	bitstream::ViterbiDecoder viterbi(code, 8 * kFrameBytes);
	Measure("Viterbi decoder for a frame", kBitRate, 8 * kFrameBytes,
		[&] { viterbi.Decode({firstSoft.Span(), secondSoft.Span()}, {.first = 0}, {}, first.Span()); });
	const bitstream::Randomizer randomizer(0x1a9);
	Measure("randomizer of a frame", kBitRate, 8 * kFrameBytes, [&] { randomizer.Apply(frame.Span()); });

	const bitstream::ReedSolomon reedSolomon(bitstream::ReedSolomon::kCcsds);
	for (const size_t errors : {0, 8, 16, 100})
	{
		Measure(std::format("Reed-Solomon, {} bytes wrong", errors).c_str(), kBitRate, 2 * kFrameBytes,
			[&]
			{
				std::array<uint8_t, bitstream::ReedSolomon::kCodewordBytes> codeword{};
				for (size_t i = 0; i < errors; ++i)
					codeword[2 * i] = static_cast<uint8_t>(i * i + 1);
				reedSolomon.Correct(codeword, {});
			});
	}

	// A frame of zeros with noise, of which hardly any codeword has to be corrected twice at 5 dB
	bitstream::CcsdsFrameDecoder frameDecoder(code, 4);
	constexpr size_t kBytesWithMarker = kFrameBytes + bitstream::CcsdsFrameDecoder::kMarker.size();
	std::array<base::AlignedBuffer<uint8_t>, 2> coded;
	std::array<base::AlignedBuffer<int16_t>, 2> soft;
	for (size_t row = 0; row < 2; ++row)
	{
		coded[row].Reset(kBytesWithMarker);
		soft[row].Reset(8 * kBytesWithMarker);
	}
	frame.Clear();
	frameDecoder.Encode(frame.Span(), coded[0].Span(), coded[1].Span());
	for (size_t row = 0; row < 2; ++row)
	{
		for (size_t i = 0; i < soft[row].Size(); ++i)
		{
			const float level = (coded[row][i / 8] >> (7 - i % 8) & 1) != 0 ? -128.0f : 128.0f;
			soft[row][i] = static_cast<int16_t>(static_cast<int>(level + noise(random)) | 1);
		}
	}
	bool isGood = false;
	Measure("a whole frame", kBitRate, 8 * kFrameBytes,
		[&] { isGood = frameDecoder.Decode({soft[0].Span(), soft[1].Span()}, {}, frame.Span()).isGood; });
	if (!isGood)
		std::printf("  but it couldn't be decoded, so it took longer\n");
}

static void MeasureMetopAhrpt()
{
	using modules::MetopAhrptDecoder;
	const test::AhrptSignal signal(36);
	const auto decoder = std::make_unique<MetopAhrptDecoder>();
	MetopAhrptDecoder::Result result;
	const auto measure = [&](const char* name, double esN0, ptrdiff_t lossEvery)
	{
		std::vector<Complex> samples = signal.Samples(MetopAhrptDecoder::kSampleRate, esN0, 20e3);
		constexpr ptrdiff_t kMissing = 100;
		const ptrdiff_t end = lossEvery > 0 ? std::ssize(samples) - 100'000 : 0;
		for (ptrdiff_t place = lossEvery / 3; place < end; place += lossEvery)
			samples.erase(samples.begin() + place, samples.begin() + place + kMissing);
		samples.resize(MetopAhrptDecoder::kWindowSamples);
		// A window overlaps with the next one
		Measure(name, MetopAhrptDecoder::kSampleRate, MetopAhrptDecoder::kWindowStep,
			[&] { decoder->Decode(samples, result); });
	};
	measure("MetOp AHRPT, 10 dB", 10, 0);
	measure("MetOp AHRPT, 5 dB", 5, 0);
	measure("MetOp AHRPT, 4 dB", 4, 0);
	measure("MetOp AHRPT, 10 dB with losses", 10, 88'000);
	measure("MetOp AHRPT, 4 dB with losses", 4, 88'000);
	measure("MetOp AHRPT, no signal", -30, 0);
}

// The time of the GPU, with that for handing it the work
static void MeasureConstellation()
{
	const gpu::Instance instance({}, false);
	const gpu::Device device(instance);
	gpu::Constellation constellation(device);
	std::mt19937 random(1);
	std::normal_distribution<float> noise(0, 6'000);
	std::vector<std::complex<int16_t>> symbols(512);
	for (std::complex<int16_t>& symbol : symbols)
		symbol = {static_cast<int16_t>(noise(random)), static_cast<int16_t>(noise(random))};

	std::printf("Constellation of 2048 dots, on %s\n", device.Name().data());
	for (const uint32_t size : {306u, 612u})
	{
		const float scale = static_cast<float>(size) / 306;
		const gpu::ConstellationView view{
			.size = size,
			.reach = 16'384,
			.dotSize = 1.6f * scale,
			.opacities = {0.95f, 0.6f, 0.35f, 0.2f},
			.color = 0xffffffff,
		};
		const gpu::Image image(device, {size, size});
		const auto drawAll = [&](int count)
		{
			const auto begin = std::chrono::steady_clock::now();
			for (int drawing = 0; drawing < count; ++drawing)
			{
				constellation.AddBatch(symbols);
				constellation.Draw(view, image);
			}
			tests::ReadImage(device, image, {1, 1}); // waits for all
			return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count();
		};
		drawAll(10);
		constexpr int kDrawings = 2'000;
		const double time = drawAll(kDrawings) / kDrawings;
		std::printf("  %-40s %8.1f us\n", std::format("{0} x {0} pixels", size).c_str(), time);
	}
}

// The share of the GPU that the spectrum needs at 20 MS/s, with the time for handing it the work
static void MeasureSpectrum()
{
	const gpu::Instance instance({}, false);
	const gpu::Device device(instance);
	std::mt19937 random(1);
	std::normal_distribution<float> noise(0, 0.1f);
	std::vector<Complex> block(kBlockSamples);
	for (Complex& sample : block)
		sample = {noise(random), noise(random)};

	std::printf("Spectrum at 20 MS/s, on %s\n", device.Name().data());
	for (int size = gpu::SpectrumAnalyzer::kMinSize; size <= gpu::SpectrumAnalyzer::kMaxSize; size *= 2)
	{
		gpu::SpectrumAnalyzer analyzer(device, {.size = size});
		gpu::SpectrumLine line;
		// Returns the time until the lines are there, for each second of signal
		const auto analyze = [&](int lines)
		{
			const auto begin = std::chrono::steady_clock::now();
			std::span<const Complex> rest;
			while (lines > 0)
			{
				if (rest.empty())
					rest = block;
				rest = rest.subspan(analyzer.Process(rest, {.sampleRate = kSampleRate}));
				while (analyzer.ReadLine(line))
					--lines;
			}
			return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
		};
		const int linesPerSecond = analyzer.Settings().lineRate;
		analyze(linesPerSecond / 2); // until the GPU's clock is up
		std::printf("  %-40s %8.1f %%\n", std::format("FFT of {}", size).c_str(), analyze(linesPerSecond) * 100);
	}
}

static void MeasureWaterfall()
{
	const gpu::Instance instance({}, false);
	const gpu::Device device(instance);
	constexpr uint32_t kWidth = 1'084;
	constexpr uint32_t kHeight = 490;
	const gpu::Image image(device, {kWidth, kHeight});
	std::mt19937 random(1);
	std::uniform_real_distribution<float> power(1e-12f, 1e-6f);

	std::printf("Waterfall of %u x %u pixels, on %s\n", kWidth, kHeight, device.Name().data());
	for (const size_t size : {16'384u, 65'536u, 262'144u})
	{
		gpu::Waterfall waterfall(device);
		gpu::SpectrumLine line{.range = {.sampleRate = kSampleRate}, .power = std::vector<float>(size)};
		std::ranges::generate(line.power, [&] { return power(random); });
		for (uint32_t row = 0; row < kHeight; ++row)
			waterfall.AddLine(line);
		gpu::WaterfallView view{
			.width = kWidth,
			.height = kHeight,
			.lowestFrequency = -kSampleRate / 2,
			.highestFrequency = kSampleRate / 2,
		};
		const auto measure = [&](const char* name, auto&& draw)
		{
			draw();
			tests::ReadImage(device, image, {1, 1}); // waits for all
			constexpr int kPictures = 50;
			const auto begin = std::chrono::steady_clock::now();
			for (int picture = 0; picture < kPictures; ++picture)
				draw();
			tests::ReadImage(device, image, {1, 1});
			const std::chrono::duration<double, std::micro> time = std::chrono::steady_clock::now() - begin;
			std::printf("  %-40s %8.1f us\n", std::format("{} bins, {}", size, name).c_str(), time.count() / kPictures);
		};
		measure("a new line", [&]
		{
			waterfall.AddLine(line);
			waterfall.Draw(view, image);
		});
		measure("another view", [&]
		{
			view.lowestFrequency += 100;
			waterfall.Draw(view, image);
		});
	}
}

struct Benchmark
{
	std::string_view name;
	void (*run)();
};

constexpr Benchmark kBenchmarks[] = {
	{"front-end", MeasureFrontEnd},
	{"real-samples", MeasureRealSamples},
	{"radio", MeasureRadio},
	{"noise-filters", MeasureNoiseFilters},
	{"broadcast", MeasureBroadcast},
	{"audio", MeasureAudio},
	{"symbols", MeasureMarkersAndSymbols},
	{"bitstream", MeasureBitstream},
	{"metop-ahrpt", MeasureMetopAhrpt},
	{"gpu-constellation", MeasureConstellation},
	{"gpu-spectrum", MeasureSpectrum},
	{"gpu-waterfall", MeasureWaterfall},
};

} // namespace tools

// With an argument, only the benchmarks whose names contain it
int main(int argc, char** argv)
{
	const std::string_view wanted = argc > 1 ? argv[1] : "";
	for (const tools::Benchmark& benchmark : tools::kBenchmarks)
	{
		if (benchmark.name.contains(wanted))
			benchmark.run();
	}
}
