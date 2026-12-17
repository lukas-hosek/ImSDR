// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/FrontEndProcessor.hpp"
#include "support/Test.hpp"

#include <array>
#include <chrono>
#include <cstring>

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
		processor.StreamStarted({.format = dsp::SampleFormat::Ci8, .sampleRate = 1000, .maxBlockSamples = kBlockSamples});
		_dspReader->Read();
		if (decimation > 1)
			_recordReader->Read();
	}

	// All samples are 0.5 + 0.25j
	void Process(const dsp::BlockInfo& info, int sampleCount = kBlockSamples)
	{
		const base::Ref<dsp::Block> block = _rawPool.TryAcquire();
		block->Prepare(info, dsp::SampleFormat::Ci8, sampleCount);
		for (size_t i = 0; i < block->WritableBytes().size(); i += 2)
		{
			block->WritableBytes()[i] = std::byte(64);
			block->WritableBytes()[i + 1] = std::byte(32);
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

TEST(FrontEndRemovesDc)
{
	FrontEndFixture fixture(1);
	fixture.processor.SetDcBlock(true);
	fixture.Process({});
	const dsp::BlockRef block = fixture.NextBlock();
	CHECK(block->Info().dcBlocked);
	CHECK(std::abs(block->Samples()[0]) < 1e-6f);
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

TEST(FrontEndKeepsFlagsUntilThereIsABlock)
{
	FrontEndFixture fixture(16);
	fixture.Process({.jumped = true}, 8);
	CHECK(!fixture.NextBlock());
	fixture.Process({.retuned = true}, 8);
	const dsp::BlockRef block = fixture.NextBlock();
	CHECK_EQUAL(block->SampleCount(), 1);
	CHECK(block->Info().jumped);
	CHECK(block->Info().retuned);
}
