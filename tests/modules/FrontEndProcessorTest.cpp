// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/FrontEndProcessor.hpp"
#include "support/Test.hpp"

#include <array>
#include <chrono>
#include <cstring>
#include <numbers>

using namespace std::chrono_literals;

// Runs the front-end without threads: raw blocks in, finished blocks out
class FrontEndFixture final
{
public:
	explicit FrontEndFixture(int decimation) : _decimation(decimation)
	{
		_dspStream.Add(_dspReader);
		_recordStream.Add(_recordReader);
		_dspStream.BeginRun({.sampleRate = 1000, .maxBlockSamples = kBlockSamples}, _dspPool);
		if (decimation > 1)
			_recordStream.BeginRun({.sampleRate = 1000, .maxBlockSamples = kBlockSamples}, _dspPool);
		processor.PrepareRun(decimation, _dspPool);
		processor.StreamStarted(
			{.format = dsp::SampleFormat::Ci8, .sampleRate = 1000, .maxBlockSamples = kBlockSamples});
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
		const base::Ref<dsp::Block> block = _rawPool.TryAcquire();
		block->Prepare(info, dsp::SampleFormat::Ci8, sampleCount);
		const std::span<std::byte> bytes = block->WritableBytes();
		for (size_t i = 0; i < bytes.size() / 2; ++i)
		{
			const double phase = 2 * std::numbers::pi * frequency * static_cast<double>(i);
			const std::complex<float> value = firstValue * std::complex<float>(std::polar(1.0, phase));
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

	static constexpr int kBlockSamples = 64;

private:
	int _decimation;
	dsp::BlockPool _rawPool{2 * kBlockSamples};
	dsp::BlockPool _dspPool{(kBlockSamples + 1) * sizeof(std::complex<float>)};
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
	CHECK(block->Info().samplesLost);
	CHECK(!block->Info().jumped);
	CHECK(!block->Info().dcBlocked);

	fixture.Process({});
	CHECK(!fixture.NextBlock()->Info().retuned);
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
	fixture.processor.SetDcBlock(true);
	fixture.Process({});
	const dsp::BlockRef block = fixture.NextBlock();
	CHECK(block->Info().dcBlocked);
	CHECK(std::abs(block->Samples()[0]) < 1e-6f);

	// The signal may have another DC part once it is switched on again
	fixture.processor.SetDcBlock(false);
	fixture.Process({});
	fixture.processor.SetDcBlock(true);
	fixture.NextBlock();
	fixture.Process({}, FrontEndFixture::kBlockSamples, {-0.5f, 0});
	CHECK(std::abs(fixture.NextBlock()->Samples()[0]) < 1e-6f);
}

// What the hardware's converter gets, so before the DC block and the decimation
TEST(FrontEndMeasuresTheRawLevel)
{
	FrontEndFixture fixture(4);
	fixture.processor.SetDcBlock(true);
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
	const auto levelAfter = [](const dsp::BlockInfo& info, uint64_t lostSamples)
	{
		FrontEndFixture fixture(4);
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
