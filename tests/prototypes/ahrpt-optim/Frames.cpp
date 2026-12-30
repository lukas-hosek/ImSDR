// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Which frames of known signals the decoder gets, one line for each case and signal: case, seed, sent frames, wrong
// frames, a sum over all that the decoder says, then the numbers of the good frames. compare.py compares the lines of
// two builds. frames <seeds> <part> <parts> [marginal]: the parts can run side by side. Only the marginal signals, of which
// some of the frames are lost, tell small differences.

#include "base/Simd.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"
#include "support/AhrptSignal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <numbers>
#include <random>
#include <set>
#include <vector>

using modules::MetopAhrptDecoder;
using Complex = std::complex<float>;

struct Case
{
	const char* name;
	double esN0;
	double span = 0; // Hz, 0 for all of it
	int lossEvery = 0; // frames
	int mostLost = 0; // samples
	double spur = 0; // its level, in parts of the signal's
	double clock = 0; // ppm
	double carrier = 20e3;
	bool isMarginal = false;
};

constexpr Case kCases[] = {
	{"3.8dB", 3.8}, {"4.0dB", 4.0, 0, 0, 0, 0, 0, 20e3, true}, {"4.2dB", 4.2, 0, 0, 0, 0, 0, 20e3, true}, {"4.4dB", 4.4}, {"5dB", 5}, {"12dB", 12},
	{"4.4dB,100ppm", 4.4, 0, 0, 0, 0, 100, -80e3},
	{"2.4MHz,4.8dB", 4.8, 2.3e6, 0, 0, 0, 0, 20e3, true}, {"2.4MHz,5dB", 5, 2.3e6}, {"2.4MHz,6dB", 6, 2.3e6}, {"2.88MHz,4.4dB", 4.4, 2.75e6, 0, 0, 0, 0, 20e3, true}, {"2MHz,10dB", 10, 2.0e6},
	{"losses,10dB", 10, 0, 8, 100}, {"losses,4.5dB", 4.5, 0, 8, 100}, {"losses-of-3000,8dB", 8, 0, 6, 3000},
	{"1or2lost,8dB", 8, 0, 3, 2}, {"1or2lost,4.5dB", 4.5, 0, 3, 2}, {"1or2lost,4.2dB", 4.2, 0, 3, 2},
	{"spur,7dB", 7, 0, 0, 0, 0.5}, {"noise", -40},
};

// Cuts off what is outside of the span, as the filter of an SDR does
static void Narrow(std::vector<Complex>& samples, double span)
{
	constexpr int kReach = 80;
	std::vector<float> filter(2 * kReach + 1);
	const double width = span / MetopAhrptDecoder::kSampleRate;
	for (int i = -kReach; i <= kReach; ++i)
	{
		const double angle = std::numbers::pi * i;
		const double ideal = i == 0 ? width : std::sin(angle * width) / angle;
		filter[static_cast<size_t>(i + kReach)] =
			static_cast<float>(ideal * (0.54 + 0.46 * std::cos(angle / (kReach + 1))));
	}
	std::vector<Complex> padded(samples.size() + 2 * kReach);
	std::ranges::copy(samples, padded.begin() + kReach);
	for (size_t n = 0; n < samples.size(); ++n)
	{
		Complex sum;
		for (size_t k = 0; k < filter.size(); ++k)
			sum += padded[n + k] * filter[k];
		samples[n] = sum;
	}
}

int main(int argc, char** argv)
{
	const unsigned seeds = argc > 1 ? static_cast<unsigned>(std::atoi(argv[1])) : 8;
	const unsigned part = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 0;
	const unsigned parts = argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 1;
	const bool isMarginalOnly = argc > 4;
	base::FlushTinyNumbersToZero();
	// For decoders with any windows: as many as it takes, and only frames count that all of them have
	constexpr size_t kFrames = 108, kFirstCounted = 6, kEndOfCounted = 96;
	constexpr double kEnd = kEndOfCounted * MetopAhrptDecoder::kFrameSamples * 1.001 + MetopAhrptDecoder::kFrameSamples;
	constexpr size_t kWindows = static_cast<size_t>((kEnd + MetopAhrptDecoder::kMarginSamples - MetopAhrptDecoder::kWindowSamples)
		/ MetopAhrptDecoder::kWindowStep) + 2;
	const auto decoder = std::make_unique<MetopAhrptDecoder>();
	const auto result = std::make_unique<MetopAhrptDecoder::Result>();
	for (unsigned seed = 1; seed <= seeds; ++seed)
	{
		if (seed % parts != part)
			continue;
		const test::AhrptSignal signal(kFrames, seed);
		for (const Case& each : kCases)
		{
			if (isMarginalOnly && !each.isMarginal)
				continue;
			std::vector<Complex> samples =
				signal.Samples(MetopAhrptDecoder::kSampleRate * (1 + each.clock * 1e-6), each.esN0, each.carrier);
			const float level = test::AhrptSignal::kNoiseLevel * static_cast<float>(std::pow(10, each.esN0 / 20));
			if (each.spur > 0)
			{
				for (size_t n = 0; n < samples.size(); ++n)
				{
					samples[n] += level * static_cast<float>(each.spur)
						* Complex(std::polar(1.0, -2 * std::numbers::pi * 60e3 / MetopAhrptDecoder::kSampleRate * static_cast<double>(n)));
				}
			}
			if (each.span > 0)
				Narrow(samples, each.span);
			if (each.lossEvery > 0)
			{
				std::minstd_rand random(seed);
				const int every = static_cast<int>(each.lossEvery * MetopAhrptDecoder::kFrameSamples);
				for (size_t place = random() % every; place + 10'000 < samples.size(); place += every / 2 + random() % every)
				{
					const auto first = samples.begin() + static_cast<ptrdiff_t>(place);
					samples.erase(first, first + 1 + static_cast<ptrdiff_t>(random() % each.mostLost));
				}
			}
			samples.resize(kWindows * MetopAhrptDecoder::kWindowStep + MetopAhrptDecoder::kWindowSamples);
			std::set<size_t> good;
			size_t wrong = 0;
			uint64_t all = 0;
			const auto add = [&all](uint64_t value) { all = (all ^ value) * 0x100000001b3 + (all >> 47); };
			for (size_t window = 0; window < kWindows; ++window)
			{
				decoder->Decode(std::span(samples).subspan(window * MetopAhrptDecoder::kWindowStep, MetopAhrptDecoder::kWindowSamples), *result);
				add(static_cast<uint64_t>(std::llround(result->snr * 100)));
				for (const modules::MetopAhrptFrame& frame : result->frames.Frames())
				{
					add(static_cast<uint64_t>(frame.wrongBits) << 1 | (frame.isGood ? 1 : 0));
					if (!frame.isGood)
						continue;
					if (const auto number = signal.NumberOf(frame.bytes))
					{
						if (*number >= kFirstCounted && *number < kEndOfCounted)
							good.insert(*number);
					}
					else
						++wrong;
				}
			}
			std::printf("%s %u %zu %zu %016lx", each.name, seed, kEndOfCounted - kFirstCounted, wrong, static_cast<unsigned long>(all));
			for (const size_t number : good)
				std::printf(" %zu", number);
			std::puts("");
		}
	}
}
