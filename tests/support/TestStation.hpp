// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/BlockPool.hpp"
#include "dsp/BlockStream.hpp"
#include "support/BroadcastStation.hpp"

#include <cmath>
#include <complex>
#include <numbers>
#include <optional>

namespace test
{

// An FM station in the span of an SDR, in blocks as a source sends them
class TestStation final
{
public:
	static constexpr double kSampleRate = 1e6;
	static constexpr int kBlockSamples = 10'000; // 10 ms
	static constexpr double kFrequency = 98.7e6;
	static constexpr double kTone = 1000;
	static constexpr uint16_t kProgramId = 0xD3C4;
	static constexpr std::string_view kStationName = "TEST FM ";
	static constexpr std::string_view kRadioText = "Test 123";

	// Mono: a tone at the full deviation. Otherwise a broadcast with a pilot, a tone on the left only, and RDS with a
	// name and a radio text.
	enum class Program
	{
		Mono,
		Broadcast,
	};

	explicit TestStation(double sdrFrequency = 98.5e6, Program program = Program::Mono) : sdrFrequency(sdrFrequency)
	{
		if (program == Program::Broadcast)
			_broadcast.emplace(kSampleRate, kProgramId, kStationName, kRadioText);
	}

	dsp::StreamInfo Info() const { return {.sampleRate = kSampleRate, .maxBlockSamples = kBlockSamples}; }

	base::Ref<dsp::Block> NextBlock()
	{
		const base::Ref<dsp::Block> block = _pool.TryAcquire();
		block->Prepare({
			.firstSample = _sampleCount,
			.centerFrequency = converter.ToRf(converter.ToTuner(sdrFrequency)),
			.converter = converter,
		}, dsp::SampleFormat::Cf32, kBlockSamples);
		for (std::complex<float>& sample : block->WritableSamples())
		{
			const double time = static_cast<double>(_sampleCount++) / kSampleRate;
			const double offset = 2 * std::numbers::pi * (kFrequency - sdrFrequency) * time;
			if (_broadcast)
			{
				sample = _broadcast->NextSample() * std::polar(1.0f, static_cast<float>(std::remainder(offset,
					2 * std::numbers::pi)));
				continue;
			}
			const double angle = offset + 75'000 / kTone * std::sin(2 * std::numbers::pi * kTone * time);
			sample = {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
		}
		return block;
	}

	// As a source does
	void Begin() { stream.BeginRun(Info(), _pool); }
	void End()
	{
		stream.EndRun(dsp::RunEnd::Stopped);
		stream.ReleaseRun();
	}

	const double sdrFrequency;
	dsp::Converter converter;
	dsp::BlockStream stream;

private:
	std::optional<BroadcastStation> _broadcast;
	dsp::BlockPool _pool{kBlockSamples * sizeof(std::complex<float>)};
	const dsp::BlockPool::Reservation _reservation = _pool.Reserve(1);
	uint64_t _sampleCount = 0;
};

} // namespace test
