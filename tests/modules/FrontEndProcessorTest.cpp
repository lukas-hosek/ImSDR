// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/FrontEndProcessor.hpp"
#include "support/AllocationCounter.hpp"
#include "support/Test.hpp"

#include <array>
#include <chrono>
#include <cstring>
#include <functional>
#include <numbers>
#include <random>

using namespace std::chrono_literals;

// Runs the front-end without threads: raw blocks in, finished blocks out
class FrontEndFixture final
{
public:
	explicit FrontEndFixture(int decimation, int blockSamples = kBlockSamples, double keptCenter = 0)
		: _decimation(decimation), _blockSamples(blockSamples)
	{
		_dspStream.Add(_dspReader);
		_recordStream.Add(_recordReader);
		_dspStream.BeginRun({.sampleRate = 1000, .maxBlockSamples = blockSamples}, _dspPool);
		if (decimation > 1)
			_recordStream.BeginRun({.sampleRate = 1000, .maxBlockSamples = blockSamples}, _dspPool);
		processor.PrepareRun(decimation, keptCenter, _dspPool);
		processor.StreamStarted(
			{.format = dsp::SampleFormat::Ci8, .sampleRate = 1000, .maxBlockSamples = blockSamples});
		_dspReader->Read();
		if (decimation > 1)
			_recordReader->Read();
	}

	// All samples are the same
	void Process(const dsp::BlockInfo& info, int sampleCount = kBlockSamples, std::complex<float> value = {0.5f, 0.25f})
	{
		ProcessTone(info, sampleCount, value, 0);
	}

	// frequency in turns per sample
	void ProcessTone(const dsp::BlockInfo& info, int sampleCount, std::complex<float> firstValue, double frequency)
	{
		ProcessSamples(info, sampleCount, [=](size_t index)
		{
			const double phase = 2 * std::numbers::pi * frequency * static_cast<double>(index);
			return firstValue * std::complex<float>(std::polar(1.0, phase));
		});
	}

	void ProcessSamples(
		const dsp::BlockInfo& info, int sampleCount, const std::function<std::complex<float>(size_t)>& sampleAt)
	{
		const base::Ref<dsp::Block> block = _rawPool.TryAcquire();
		block->Prepare(info, dsp::SampleFormat::Ci8, sampleCount);
		const std::span<std::byte> bytes = block->WritableBytes();
		for (size_t i = 0; i < bytes.size() / 2; ++i)
		{
			const std::complex<float> value = sampleAt(i);
			bytes[2 * i] = static_cast<std::byte>(static_cast<int8_t>(value.real() * 128));
			bytes[2 * i + 1] = static_cast<std::byte>(static_cast<int8_t>(value.imag() * 128));
		}
		processor.Process(*block);
	}

	// Null if there is none. With decimation, checks that the record stream got the same one.
	dsp::BlockRef NextBlock()
	{
		const dsp::BlockRef block = _dspReader->TryRead().block;
		const dsp::BlockRef recordBlock = _recordReader->TryRead().block;
		if (_decimation > 1)
			CHECK(recordBlock == block);
		else
			CHECK(!recordBlock);
		return block;
	}

	int Decimation() const { return _decimation; }

	static constexpr int kBlockSamples = 64;

private:
	int _decimation;
	int _blockSamples;
	dsp::BlockPool _rawPool{2 * static_cast<size_t>(_blockSamples)};
	dsp::BlockPool _dspPool{static_cast<size_t>(_blockSamples + 1) * sizeof(std::complex<float>)};
	dsp::BlockPool::Reservation _rawReservation = _rawPool.Reserve(1);
	dsp::BlockPool::Reservation _dspReservation = _dspPool.Reserve(1);
	dsp::BlockStream _dspStream;
	dsp::BlockStream _recordStream;
	base::Ref<dsp::StreamReader> _dspReader = base::MakeRef<dsp::StreamReader>(1ms);
	base::Ref<dsp::StreamReader> _recordReader = base::MakeRef<dsp::StreamReader>(1ms);

public:
	modules::FrontEndProcessor processor{_dspStream, _recordStream};
};

TEST(FrontEndConvertsAndKeepsTheDescription)
{
	FrontEndFixture fixture(1);
	const dsp::BlockInfo info = {
		.firstSample = 128,
		.centerFrequency = 5e6,
		.time = std::chrono::system_clock::time_point(5s),
		.retuned = true,
		.readjusted = true,
		.samplesLost = true,
		.converter = {dsp::Converter::Mixing::SdrMinusLo, 125e6},
	};
	fixture.Process(info);
	const dsp::BlockRef block = fixture.NextBlock();
	CHECK_EQUAL(block->SampleCount(), 64);
	CHECK(block->Samples()[63] == std::complex<float>(0.5f, 0.25f));
	CHECK_EQUAL(block->Info().centerFrequency, 5e6);
	CHECK(block->Info().time == info.time);
	CHECK(block->Info().converter == info.converter);
	CHECK(block->Info().retuned);
	CHECK(block->Info().readjusted);
	CHECK(block->Info().samplesLost);
	CHECK(!block->Info().jumped);
	CHECK(!block->Info().dcBlocked);

	fixture.Process({});
	const dsp::BlockRef next = fixture.NextBlock();
	CHECK(!next->Info().retuned && !next->Info().readjusted);
}

TEST(FrontEndTurnsMirroredSamplesUpright)
{
	FrontEndFixture fixture(1);
	fixture.Process({.mirrored = true});
	const dsp::BlockRef block = fixture.NextBlock();
	CHECK(block->Samples()[0] == std::complex<float>(0.25f, 0.5f));
	CHECK(!block->Info().mirrored);
}

TEST(FrontEndGivesUprightSignalsThroughEveryConverter)
{
	using enum dsp::Converter::Mixing;
	constexpr double kRate = 1000;
	constexpr double kCenter = 400e6;
	constexpr double kTone = kCenter + 125;
	for (const dsp::Converter& converter : {dsp::Converter(), dsp::Converter{SdrPlusLo, 300e6},
			 dsp::Converter{SdrMinusLo, 125e6}, dsp::Converter{LoMinusSdr, 1000e6}})
	{
		// Where a real tuner would find the tone
		const double received = converter.ToTuner(kTone) - converter.ToTuner(kCenter);
		FrontEndFixture fixture(1);
		fixture.ProcessTone({.centerFrequency = kCenter, .mirrored = converter.IsMirroring(), .converter = converter},
			FrontEndFixture::kBlockSamples, 0.5f, received / kRate);
		const dsp::BlockRef block = fixture.NextBlock();
		for (size_t i = 1; i < block->Samples().size(); ++i)
		{
			const double step = std::arg(block->Samples()[i] * std::conj(block->Samples()[i - 1]));
			CHECK_NEAR(block->Info().centerFrequency + step / (2 * std::numbers::pi) * kRate, kTone, 3);
		}
	}
}

TEST(FrontEndRemovesDc)
{
	FrontEndFixture fixture(1);
	fixture.processor.SetCorrections({.dcBlock = true});
	fixture.Process({});
	const dsp::BlockRef block = fixture.NextBlock();
	CHECK(block->Info().dcBlocked);
	CHECK(std::abs(block->Samples()[0]) < 1e-6f);

	// The signal may have another DC part once it is switched on again
	fixture.processor.SetCorrections({});
	fixture.Process({});
	fixture.processor.SetCorrections({.dcBlock = true});
	fixture.NextBlock();
	fixture.Process({}, FrontEndFixture::kBlockSamples, {-0.5f, 0});
	CHECK(std::abs(fixture.NextBlock()->Samples()[0]) < 1e-6f);
}

// What the hardware's converter gets, so before the DC block and the decimation
TEST(FrontEndMeasuresTheRawLevel)
{
	FrontEndFixture fixture(4);
	fixture.processor.SetCorrections({.dcBlock = true});
	CHECK_EQUAL(fixture.processor.TakeRawLevel().peak, 0.0f);
	fixture.Process({}, FrontEndFixture::kBlockSamples, {0.5f, -0.75f});
	fixture.Process({}, FrontEndFixture::kBlockSamples, {0.25f, 0});
	const dsp::SignalLevel first = fixture.processor.TakeRawLevel();
	CHECK_EQUAL(first.power, 0.0625f);
	CHECK_EQUAL(first.peak, 0.75f);
	// Nobody has to see the same peak twice, but the signal is still there
	const dsp::SignalLevel second = fixture.processor.TakeRawLevel();
	CHECK_EQUAL(second.power, 0.0625f);
	CHECK_EQUAL(second.peak, 0.0f);

	fixture.Process({});
	fixture.processor.StreamEnded(dsp::RunEnd::Stopped);
	CHECK_EQUAL(fixture.processor.TakeRawLevel().power, 0.0f);
	CHECK_EQUAL(fixture.processor.TakeRawLevel().peak, 0.0f);
}

TEST(FrontEndCountsDecimatedSamples)
{
	FrontEndFixture fixture(4);
	fixture.Process({.firstSample = 0});
	CHECK_EQUAL(fixture.NextBlock()->Info().firstSample, 0u);
	fixture.Process({.firstSample = 64});
	const dsp::BlockRef second = fixture.NextBlock();
	CHECK_EQUAL(second->Info().firstSample, 16u);
	CHECK_EQUAL(second->SampleCount(), 16);
	fixture.processor.SamplesLost(640);
	fixture.Process({.firstSample = 768});
	CHECK_EQUAL(fixture.NextBlock()->Info().firstSample, 192u);
}

// Somebody holds all blocks
TEST(FrontEndCountsWhatItHasNoBlockFor)
{
	for (const int decimation : {1, 4})
	{
		FrontEndFixture fixture(decimation);
		std::vector<dsp::BlockRef> held;
		do
		{
			fixture.Process({});
			held.push_back(fixture.NextBlock());
		}
		while (held.back() && held.size() < 100);
		fixture.Process({.jumped = true});
		CHECK(!fixture.NextBlock());
		fixture.Process({.retuned = true});
		const size_t processedCount = held.size() + 2;
		held.clear();
		fixture.Process({.centerFrequency = 5e6});
		const dsp::BlockRef block = fixture.NextBlock();
		CHECK_EQUAL(block->Info().firstSample, processedCount * 64 / static_cast<size_t>(decimation));
		// The flags wait for a block that can carry them
		CHECK(block->Info().jumped);
		CHECK(block->Info().retuned);
		CHECK(!block->Info().samplesLost);
		CHECK_EQUAL(block->Info().centerFrequency, 5e6);
	}
}

TEST(FrontEndFiltersNeverMixTwoSignals)
{
	for (const double keptCenter : {0.0, 50.0})
	{
		const auto levelAfter = [keptCenter](const dsp::BlockInfo& info, uint64_t lostSamples)
		{
			FrontEndFixture fixture(4, FrontEndFixture::kBlockSamples, keptCenter);
			fixture.Process({});
			fixture.NextBlock();
			if (lostSamples > 0)
				fixture.processor.SamplesLost(lostSamples);
			fixture.Process(info, FrontEndFixture::kBlockSamples, 0);
			float level = 0;
			const dsp::BlockRef block = fixture.NextBlock();
			for (const std::complex<float> sample : block->Samples())
				level = std::max(level, std::abs(sample));
			return level;
		};
		CHECK(levelAfter({}, 0) > 0.1f);
		CHECK_EQUAL(levelAfter({}, 64), 0.0f);
		CHECK_EQUAL(levelAfter({.retuned = true}, 0), 0.0f);
		CHECK_EQUAL(levelAfter({.samplesLost = true}, 0), 0.0f);
		CHECK_EQUAL(levelAfter({.jumped = true}, 0), 0.0f);
	}
}

// Decimation that keeps another part of the span than its middle
TEST(FrontEndKeepsThePartAroundAnotherCenter)
{
	constexpr int kBlockSamples = 16'384;
	constexpr double kRate = 1000; // that of the fixture
	constexpr double kKeptCenter = 210;
	constexpr double kPlace = 0.2; // of the tone, as a part of the new rate
	for (const int decimation : {2, 4, 16})
	{
		for (const bool isMirrored : {false, true})
		{
			// The second half of the block, when the filters are full
			const auto receive = [&](double frequency)
			{
				FrontEndFixture fixture(decimation, kBlockSamples, kKeptCenter);
				fixture.ProcessTone(
					{.centerFrequency = 5e6, .mirrored = isMirrored}, kBlockSamples, 0.5f, frequency / kRate);
				const dsp::BlockRef block = fixture.NextBlock();
				CHECK_EQUAL(block->SampleCount(), kBlockSamples / decimation);
				// The producer has given the block the frequency of what is kept
				CHECK_EQUAL(block->Info().centerFrequency, 5e6);
				const std::span<const std::complex<float>> samples = block->Samples();
				return std::vector(samples.begin() + samples.size() / 2, samples.end());
			};
			const std::vector<std::complex<float>> kept = receive(kKeptCenter + kPlace * kRate / decimation);
			std::complex<double> turn;
			for (size_t i = 1; i < kept.size(); ++i)
				turn += kept[i] * std::conj(kept[i - 1]);
			CHECK_NEAR(std::arg(turn) / (2 * std::numbers::pi), isMirrored ? -kPlace : kPlace, 1e-4);
			for (const std::complex<float> sample : kept)
				CHECK_NEAR(std::abs(sample), 0.5, 0.02);
			// Twice as far on the other side of the centre, this would be kept if the shift went the wrong way
			for (const std::complex<float> sample : receive(-kKeptCenter))
				CHECK(std::abs(sample) < 0.02f);
		}
	}
}

TEST(FrontEndKeepsAnotherPartWithoutJumpsBetweenBlocks)
{
	constexpr int kBlockSamples = 4096;
	const auto toneAt = [](size_t index)
	{
		return std::complex<float>(std::polar(0.5, 2 * std::numbers::pi * 0.23 * static_cast<double>(index)));
	};
	const auto receive = [&](std::span<const int> lengths)
	{
		FrontEndFixture fixture(4, kBlockSamples, 210);
		std::vector<std::complex<float>> received;
		size_t position = 0;
		for (const int length : lengths)
		{
			fixture.ProcessSamples({}, length, [&](size_t index) { return toneAt(position + index); });
			position += static_cast<size_t>(length);
			if (const dsp::BlockRef block = fixture.NextBlock())
				received.insert(received.end(), block->Samples().begin(), block->Samples().end());
		}
		return received;
	};
	const std::vector<std::complex<float>> whole = receive(std::array{kBlockSamples});
	const std::vector<std::complex<float>> pieces = receive(std::array{4, 300, 1, 2, 1021, 256, 2512});
	CHECK_EQUAL(whole.size(), 1024u);
	CHECK_EQUAL(pieces.size(), whole.size());
	for (size_t i = 0; i < whole.size(); ++i)
		CHECK(std::abs(pieces[i] - whole[i]) < 1e-6f);
}

TEST(FrontEndKeepsAnotherPartWithoutAllocating)
{
	FrontEndFixture fixture(4, 4096, 210);
	fixture.ProcessTone({}, 4096, 0.5f, 0.23);
	fixture.NextBlock();
	const std::function<std::complex<float>(size_t)> silence = [](size_t) { return std::complex<float>(); };
	const uint64_t before = test::AllocationCount();
	for (const dsp::BlockInfo& info : {dsp::BlockInfo{}, dsp::BlockInfo{.retuned = true, .mirrored = true},
			 dsp::BlockInfo{.mirrored = true}, dsp::BlockInfo{.retuned = true}})
	{
		fixture.ProcessSamples(info, 4096, silence);
		fixture.NextBlock();
	}
	CHECK_EQUAL(test::AllocationCount(), before);
}

// A tone with an image, in the noise of a receiver, and how strong the image is in the output
class ImageTester final
{
public:
	explicit ImageTester(int decimation)
		: fixture(decimation, kBlockSamples), _frequency(kOutputFrequency / decimation) {}

	// The strength of the image in the block, as a part of the tone's
	float Process(const dsp::BlockInfo& info = {})
	{
		// Continued from block to block, as these are no whole number of turns
		fixture.ProcessSamples(info, kBlockSamples, [this](size_t)
		{
			_phase = std::remainder(_phase + 2 * std::numbers::pi * _frequency, 2 * std::numbers::pi);
			const std::complex<float> tone = 0.6f * std::complex<float>(std::polar(1.0, _phase));
			return tone + image * std::conj(tone) + std::complex<float>(_noise(_random), _noise(_random));
		});
		const dsp::BlockRef block = fixture.NextBlock();
		std::complex<float> product;
		float power = 0;
		for (const std::complex<float> sample : block->Samples())
		{
			product += sample * sample;
			power += std::norm(sample);
		}
		// The tone and its image turn in opposite directions, so only their product stands still
		return std::abs(product) / power / 2;
	}

	// Until the balancer has made its first estimate and has faded it in
	float ProcessUntilBalanced()
	{
		float strength = 0;
		for (int sampleCount = 0; sampleCount < 450 * 2048 * fixture.Decimation(); sampleCount += kBlockSamples)
			strength = Process();
		return strength;
	}

	static constexpr float kGone = 0.004f;
	static constexpr int kBlockSamples = 8192;
	FrontEndFixture fixture;
	std::complex<float> image{0.03f, 0.04f};

private:
	static constexpr double kOutputFrequency = 0.2; // in turns per sample of the output

	double _frequency;
	double _phase = 0;
	std::minstd_rand _random;
	std::normal_distribution<float> _noise{0, 0.006f};
};

TEST(FrontEndRemovesImages)
{
	for (const int decimation : {1, 4})
	{
		ImageTester tester(decimation);
		CHECK_NEAR(tester.ProcessUntilBalanced(), 0.05, 0.002);
		tester.fixture.processor.SetCorrections({.iqBalancer = true});
		CHECK_NEAR(tester.Process(), 0.05, 0.002);
		CHECK(tester.ProcessUntilBalanced() < ImageTester::kGone);

		tester.fixture.processor.SetCorrections({});
		CHECK_NEAR(tester.Process(), 0.05, 0.002);
		// Begins again, as the receiver may have changed in the meantime
		tester.fixture.processor.SetCorrections({.iqBalancer = true});
		CHECK_NEAR(tester.Process(), 0.05, 0.002);
		CHECK(tester.ProcessUntilBalanced() < ImageTester::kGone);
	}
}

TEST(FrontEndKeepsItsBalanceAfterTuning)
{
	ImageTester tester(1);
	tester.fixture.processor.SetCorrections({.iqBalancer = true});
	tester.ProcessUntilBalanced();
	CHECK(tester.Process({.retuned = true}) < ImageTester::kGone);
	CHECK(tester.Process({.jumped = true}) < ImageTester::kGone);
	CHECK(tester.Process() < ImageTester::kGone);
	// The other way round, the old correction would make this image twice as strong
	CHECK_NEAR(tester.Process({.mirrored = true}), 0.05, 0.002);
	CHECK_NEAR(tester.Process({.mirrored = true}), 0.05, 0.002);
}

// Where the images get stronger along the band, the balancer needs the samples around each one
TEST(FrontEndBalancerNeverMixesTwoSignals)
{
	constexpr int kBlockSamples = 8192;
	FrontEndFixture fixture(1, kBlockSamples);
	fixture.processor.SetCorrections({.iqBalancer = true});
	double position = 0;
	const auto processTones = [&]
	{
		fixture.ProcessSamples({}, kBlockSamples, [&position](size_t)
		{
			position += 2 * std::numbers::pi;
			const std::complex<float> upper(std::polar(0.4, 0.21 * position));
			const std::complex<float> lower(std::polar(0.4, -0.12 * position));
			return upper + 0.06f * std::conj(upper) + lower - 0.03f * std::conj(lower);
		});
		fixture.NextBlock();
	};
	const auto levelAfter = [&](const dsp::BlockInfo& info)
	{
		fixture.Process(info, kBlockSamples, 0);
		float level = 0;
		const dsp::BlockRef block = fixture.NextBlock();
		for (const std::complex<float> sample : block->Samples())
			level = std::max(level, std::abs(sample));
		return level;
	};
	for (int sampleCount = 0; sampleCount < 450 * 2048; sampleCount += kBlockSamples)
		processTones();
	CHECK(levelAfter({}) > 0.001f);
	for (const dsp::BlockInfo& info : {dsp::BlockInfo{.retuned = true}, dsp::BlockInfo{.samplesLost = true},
			 dsp::BlockInfo{.jumped = true}})
	{
		processTones();
		CHECK_EQUAL(levelAfter(info), 0.0f);
	}
	processTones();
	fixture.processor.SamplesLost(kBlockSamples);
	CHECK_EQUAL(levelAfter({}), 0.0f);
}

// Otherwise the old averages would count for a long time
TEST(FrontEndMeasuresAgainWhenTheReceiverChanges)
{
	for (const dsp::BlockInfo& info : {dsp::BlockInfo{.retuned = true}, dsp::BlockInfo{.readjusted = true}})
	{
		ImageTester tester(1);
		tester.fixture.processor.SetCorrections({.iqBalancer = true});
		tester.ProcessUntilBalanced();
		CHECK(tester.ProcessUntilBalanced() < ImageTester::kGone);
		tester.image = {-0.01f, 0.02f};
		CHECK(tester.Process(info) > 0.02f);
		CHECK(tester.ProcessUntilBalanced() < ImageTester::kGone);
	}
}

TEST(FrontEndBalancesWithoutAllocating)
{
	ImageTester tester(4);
	tester.fixture.processor.SetCorrections({.dcBlock = true, .iqBalancer = true});
	tester.Process();
	const uint64_t before = test::AllocationCount();
	CHECK(tester.ProcessUntilBalanced() < ImageTester::kGone);
	tester.Process({.retuned = true});
	tester.fixture.processor.SetCorrections({});
	tester.Process();
	tester.fixture.processor.SetCorrections({.iqBalancer = true});
	tester.Process();
	CHECK_EQUAL(test::AllocationCount(), before);
}
