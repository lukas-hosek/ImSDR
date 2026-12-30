// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/CarrierSearch.hpp"
#include "dsp/Interpolator.hpp"
#include "dsp/MarkerCorrelator.hpp"
#include "dsp/MarkerPath.hpp"
#include "dsp/PhaseTracker.hpp"
#include "dsp/PowerNormalizer.hpp"
#include "dsp/SymbolEqualizer.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Test.hpp"

#include <cmath>
#include <complex>
#include <numbers>
#include <random>
#include <vector>

// tests/test_symbols.py compares the results with numpy

using Samples = std::vector<std::complex<float>>;

constexpr size_t kFrameSymbols = 500;
constexpr double kFrameSamples = 2 * kFrameSymbols;

static dsp::MarkerCorrelator::Pattern MakeMarker()
{
	std::minstd_rand random(3);
	dsp::MarkerCorrelator::Pattern marker(24);
	for (std::complex<float>& symbol : marker)
		symbol = {random() / 7 % 2 == 0 ? 1.0f : -1.0f, random() / 7 % 2 == 0 ? 1.0f : -1.0f};
	return marker;
}

// QPSK with a power of 1 and some noise, two samples for each symbol, and a marker at the beginning of every frame
static Samples MakeSignal(size_t frames, double carrier)
{
	const dsp::MarkerCorrelator::Pattern marker = MakeMarker();
	std::minstd_rand random(4);
	std::normal_distribution<float> noise(0, 0.1f);
	Samples samples;
	for (size_t symbol = 0; symbol < frames * kFrameSymbols; ++symbol)
	{
		const size_t inFrame = symbol % kFrameSymbols;
		const std::complex<float> value = inFrame < marker.size()
			? marker[inFrame]
			: std::complex<float>(random() / 7 % 2 == 0 ? 1.0f : -1.0f, random() / 7 % 2 == 0 ? 1.0f : -1.0f);
		for (size_t i = 0; i < dsp::MarkerCorrelator::kSamplesPerSymbol; ++i)
		{
			const double phase = 2 * std::numbers::pi * carrier * static_cast<double>(samples.size());
			samples.push_back(value * std::polar(std::sqrt(0.5f), static_cast<float>(phase))
				+ std::complex<float>(noise(random), noise(random)));
		}
	}
	return samples;
}

TEST(CarrierIsFoundWithoutAllocating)
{
	const Samples samples = MakeSignal(40, 0.03);
	dsp::CarrierSearch search(4, 0.05, 4096);
	const uint64_t before = test::AllocationCount();
	const double carrier = search.Find(samples).front();
	CHECK_EQUAL(test::AllocationCount(), before);
	CHECK_NEAR(carrier, 0.03, 0.5 / 4096 / 4);
}

// Where samples are missing, one stretch ends and another begins
TEST(MarkersAreFoundWithoutAllocating)
{
	constexpr size_t kFrames = 20;
	constexpr ptrdiff_t kMissing = 77;
	constexpr double kFirstMarker = 600;
	Samples samples = MakeSignal(kFrames + 1, 0);
	samples.erase(samples.begin() + 9'500, samples.begin() + 9'500 + kMissing);
	samples.erase(samples.begin(), samples.begin() + static_cast<ptrdiff_t>(kFrameSamples - kFirstMarker));
	samples.resize(kFrames * kFrameSymbols * 2 + 100);
	const std::vector<dsp::MarkerCorrelator::Pattern> patterns = {MakeMarker()};
	const dsp::MarkerCorrelator correlator(patterns, 3.5f);
	dsp::MarkerPath path({.frameSamples = kFrameSamples, .offsets = {0}, .patternStep = 0}, samples.size());
	std::vector<float> scores(samples.size());

	const uint64_t before = test::AllocationCount();
	correlator.Score(samples, 0, scores);
	const std::span<dsp::MarkerPath::Marker> markers = path.Find(scores);
	for (dsp::MarkerPath::Marker& marker : markers)
		marker.place += correlator.FindOffset(samples, marker.pattern, marker.patternPlace);
	const std::span<const dsp::MarkerPath::Stretch> stretches = path.FindStretches(markers);
	CHECK_EQUAL(test::AllocationCount(), before);

	CHECK_EQUAL(markers.size(), kFrames);
	CHECK_EQUAL(stretches.size(), 2u);
	if (stretches.size() != 2)
		return;
	CHECK_EQUAL(stretches[0].first, 0u);
	CHECK_EQUAL(stretches[0].last, 8u);
	CHECK_EQUAL(stretches[1].first, 9u);
	CHECK_EQUAL(stretches[1].last, kFrames - 1);
	for (const dsp::MarkerPath::Stretch& stretch : stretches)
	{
		const double expected = kFirstMarker - (&stretch == &stretches[0] ? 0.0 : static_cast<double>(kMissing));
		CHECK_NEAR(stretch.PlaceOf(12), 12 * kFrameSamples + expected, 0.6);
	}
}

TEST(TooFewSamplesHaveNoMarkers)
{
	dsp::MarkerPath path({.frameSamples = kFrameSamples, .offsets = {0}, .patternStep = 0}, 5'000);
	CHECK(path.Find(std::vector<float>(2)).empty());
	CHECK(path.Find(std::vector<float>(900)).empty());
	CHECK(path.FindStretches({}).empty());
}

// Also in the steps between, the results of one block are the input of the next one
TEST(SymbolsAreMadeWithoutAllocating)
{
	Samples samples = MakeSignal(20, 2e-5);
	Samples steady = samples;
	dsp::PowerNormalizer normalizer(1'000, steady.size());
	const dsp::Interpolator interpolator(16);
	dsp::SymbolEqualizer equalizer(6);
	dsp::PhaseTracker tracker(4, 64, 4, samples.size() / 2);
	Samples onTime(samples.size());
	Samples symbols(samples.size() / 2);

	const uint64_t before = test::AllocationCount();
	normalizer.Process(steady);
	interpolator.Read(samples, 0, 1, onTime);
	equalizer.AddSamples(onTime);
	for (int round = 0; round < 3; ++round)
	{
		equalizer.Equalize(onTime, symbols);
		tracker.Measure(symbols, {});
		tracker.TurnBack(symbols);
		for (std::complex<float>& symbol : symbols)
			symbol = {std::copysign(1.0f, symbol.real()), std::copysign(1.0f, symbol.imag())};
		tracker.TurnAgain(symbols);
		equalizer.AddSymbols(onTime, symbols);
		equalizer.Learn();
	}
	equalizer.Equalize(onTime, symbols);
	tracker.Measure(symbols, {});
	tracker.TurnBack(symbols);
	CHECK_EQUAL(test::AllocationCount(), before);

	float furthest = 0;
	for (const std::complex<float> symbol : std::span(symbols).subspan(10, symbols.size() - 20))
		furthest = std::max({furthest, std::abs(std::abs(symbol.real()) - 1), std::abs(std::abs(symbol.imag()) - 1)});
	CHECK(furthest < 0.6f);
}
