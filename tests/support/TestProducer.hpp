// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/BlockPool.hpp"
#include "dsp/BlockStream.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

namespace test
{

constexpr int kBlockSamples = 64;
constexpr double kSampleRate = 64'000; // one block per millisecond

// Produces runs of numbered samples, as a source does
class TestProducer final
{
public:
	dsp::BlockStream& Stream() { return _stream; }

	void Begin(const dsp::StreamInfo& info = {.sampleRate = kSampleRate, .maxBlockSamples = kBlockSamples})
	{
		_pools.push_back(std::make_unique<dsp::BlockPool>(kBlockSamples * sizeof(std::complex<float>)));
		_reservation.emplace(_pools.back()->Reserve(1));
		_stream.BeginRun(info, *_pools.back());
		_sampleCount = 0;
	}

	bool Publish()
	{
		const base::Ref<dsp::Block> block = _pools.back()->TryAcquire();
		if (!block)
			return false;
		block->Prepare({.firstSample = _sampleCount}, dsp::SampleFormat::Cf32, kBlockSamples);
		std::ranges::fill(block->WritableSamples(), Content(_sampleCount));
		_stream.Publish(block);
		_sampleCount += kBlockSamples;
		return true;
	}

	void Skip(int sampleCount) { _sampleCount += static_cast<uint64_t>(sampleCount); }

	void Release()
	{
		_stream.ReleaseRun();
		_reservation.reset();
	}

	uint64_t SampleCount() const { return _sampleCount; }
	bool IsIdle() const { return std::ranges::all_of(_pools, [](const auto& pool) { return pool->IsIdle(); }); }

	static std::complex<float> Content(uint64_t firstSample) { return static_cast<float>(firstSample % 100'003); }

private:
	std::vector<std::unique_ptr<dsp::BlockPool>> _pools; // first, because it has to outlive everything that uses blocks
	dsp::BlockStream _stream;
	std::optional<dsp::BlockPool::Reservation> _reservation;
	uint64_t _sampleCount = 0;
};

} // namespace test
