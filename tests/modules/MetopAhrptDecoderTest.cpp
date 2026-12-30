// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"
#include "support/AhrptSignal.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>
#include <random>
#include <vector>

using modules::MetopAhrptDecoder;
using modules::MetopAhrptFrame;
using modules::MetopAhrptFrameRow;
using test::AhrptSignal;

static MetopAhrptFrame MakeFrame(double frames, uint8_t content, bool isGood = true)
{
	MetopAhrptFrame frame;
	frame.place = frames * MetopAhrptFrame::kSamples;
	frame.isGood = isGood;
	frame.bytes.fill(content);
	return frame;
}

// test_metop_ahrpt.py checks how many frames survive which damage
TEST(FramesOfAWindowAreDecodedWithoutAllocating)
{
	constexpr size_t kLossFrame = 15;
	constexpr ptrdiff_t kMissing = 100;
	const AhrptSignal signal(36);
	std::vector<std::complex<float>> samples = signal.Samples(MetopAhrptDecoder::kSampleRate, 10, 30e3);
	const auto placeOf = [](double frame) { return AhrptSignal::PlaceOf(frame, MetopAhrptDecoder::kSampleRate); };
	const auto loss = static_cast<ptrdiff_t>(placeOf(kLossFrame + 0.4));
	samples.erase(samples.begin() + loss, samples.begin() + loss + kMissing);
	samples.resize(MetopAhrptDecoder::kWindowSamples);
	const auto decoder = std::make_unique<MetopAhrptDecoder>();
	MetopAhrptDecoder::Result result;

	const uint64_t before = test::AllocationCount();
	decoder->Decode(samples, result);
	CHECK_EQUAL(test::AllocationCount(), before);

	CHECK(result.hasSignal);
	CHECK_NEAR(result.snr, 10, 0.3);
	CHECK_NEAR(result.pace, MetopAhrptDecoder::kFrameSamples, 0.05);
	// A frame that begins just inside the margin of 4 frames at the end is there too
	constexpr size_t kFirst = 4;
	constexpr size_t kCount = 25;
	CHECK_EQUAL(result.frames.Frames().size(), kCount);
	for (size_t i = 0; i < std::min(kCount, result.frames.Frames().size()); ++i)
	{
		const MetopAhrptFrame& frame = result.frames.Frames()[i];
		CHECK(frame.isGood);
		CHECK(frame.bytes == signal.Frames()[kFirst + i]);
		CHECK_EQUAL(frame.pattern, (2 * (kFirst + i)) % 3);
		const double place = placeOf(static_cast<double>(kFirst + i));
		CHECK_NEAR(frame.place, kFirst + i > kLossFrame ? place - kMissing : place, 0.3);
		CHECK(frame.receivedBits > 10'000 && frame.wrongBits < frame.receivedBits / 100);
	}
	// All symbols are near one of the four that can be sent
	int farCount = 0;
	for (const std::complex<int16_t> symbol : result.symbols)
	{
		const auto isFar = [](int16_t part)
		{
			return std::abs(std::abs(part) - MetopAhrptDecoder::kSymbolLevel) > 8'000;
		};
		farCount += isFar(symbol.real()) || isFar(symbol.imag()) ? 1 : 0;
	}
	CHECK(farCount < 10);
}

TEST(OtherWindowsHaveNoFrames)
{
	const auto decoder = std::make_unique<MetopAhrptDecoder>();
	MetopAhrptDecoder::Result result;
	std::vector<std::complex<float>> window(MetopAhrptDecoder::kWindowSamples);
	const auto isEmpty = [&]
	{
		// What an earlier window had mustn't stay
		result.frames.Add(MakeFrame(5, 1));
		result.hasSignal = true;
		decoder->Decode(window, result);
		return !result.hasSignal && result.frames.Frames().empty();
	};
	CHECK(isEmpty());
	CHECK(result.symbols == decltype(result.symbols)());
	std::ranges::fill(window, std::complex(0.5f, 0.0f));
	CHECK(isEmpty());
	std::minstd_rand random;
	std::normal_distribution<float> noise;
	std::ranges::generate(window, [&] { return std::complex(noise(random), noise(random)); });
	CHECK(isEmpty());
}

TEST(FrameThatWasDecodedTwiceIsThereOnce)
{
	MetopAhrptFrameRow row(4);
	row.Add(MakeFrame(2, 1));
	row.Add(MakeFrame(1, 2));
	row.Add(MakeFrame(2.2, 1));
	CHECK_EQUAL(row.Frames().size(), 2u);
	CHECK(row.Frames()[0].bytes[0] == 2 && row.Frames()[1].bytes[0] == 1);
	// Where samples are missing, two different ones can be near each other
	row.Add(MakeFrame(2.2, 3));
	CHECK_EQUAL(row.Frames().size(), 3u);
	CHECK(row.HasGoodFrame(2.01 * MetopAhrptFrame::kSamples));
	CHECK(!row.HasGoodFrame(1.5 * MetopAhrptFrame::kSamples));
	row.Add(MakeFrame(3, 4));
	row.Add(MakeFrame(4, 5));
	CHECK_EQUAL(row.Frames().size(), 4u); // the row is full
}

TEST(GoodFrameTakesThePlaceOfFailedAttempts)
{
	MetopAhrptFrameRow row(8);
	row.Add(MakeFrame(1, 1, false));
	row.Add(MakeFrame(1.1, 2, false));
	CHECK_EQUAL(row.Frames().size(), 1u);
	CHECK(!row.HasGoodFrame(MetopAhrptFrame::kSamples));
	row.Add(MakeFrame(1.1, 3));
	row.Add(MakeFrame(1.1, 4, false));
	CHECK_EQUAL(row.Frames().size(), 1u);
	CHECK(row.Frames()[0].isGood);
}

TEST(FramesAreTakenInTheirOrder)
{
	MetopAhrptFrameRow row(8);
	for (const int number : {3, 1, 4, 2})
		row.Add(MakeFrame(number, static_cast<uint8_t>(number)));
	std::vector<int> taken;
	const auto take = [&taken](const MetopAhrptFrame& frame) { taken.push_back(frame.bytes[0]); };
	row.TakeBefore(2.5 * MetopAhrptFrame::kSamples, take);
	CHECK(taken == std::vector({1, 2}));
	row.TakeBefore(9 * MetopAhrptFrame::kSamples, take);
	CHECK(taken == std::vector({1, 2, 3, 4}));
	CHECK(row.Frames().empty());
}
