// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/sources/player/PlayerSource.hpp"

#include <algorithm>
#include <complex>
#include <cstddef>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace test
{

// The producer's part of a stream, which the test plays
class FakeProducer final
{
public:
	dsp::BlockStream& Stream() { return _stream; }

	void BeginRun(const dsp::StreamInfo& info)
	{
		// Room for the samples in any format. The first run sets how many.
		if (!_pool)
			_pool.emplace(static_cast<size_t>(info.maxBlockSamples) * sizeof(std::complex<float>));
		_format = info.format;
		_reservation.emplace(_pool->Reserve(2));
		_stream.BeginRun(info, *_pool);
	}

	// The bytes as the samples of one block. False if a consumer holds too many blocks.
	bool Publish(const dsp::BlockInfo& info, std::span<const std::byte> bytes)
	{
		const base::Ref<dsp::Block> block = _pool->TryAcquire();
		if (!block)
			return false;
		block->Prepare(info, _format, static_cast<int>(bytes.size()) / dsp::BytesPerSample(_format));
		std::ranges::copy(bytes, block->WritableBytes().begin());
		_stream.Publish(block);
		return true;
	}

	// Only between two runs: no consumer has a block any more
	bool IsIdle() const { return !_pool || _pool->IsIdle(); }

	void EndRun(dsp::RunEnd end = dsp::RunEnd::Stopped)
	{
		_stream.EndRun(end);
		_stream.ReleaseRun();
		_reservation.reset();
	}

private:
	std::optional<dsp::BlockPool> _pool;
	dsp::BlockStream _stream;
	dsp::SampleFormat _format = dsp::SampleFormat::Cf32;
	std::optional<dsp::BlockPool::Reservation> _reservation;
};

// An SDR. The test decides when it has stopped or closed.
class FakeSource final : public modules::IIqSource
{
public:
	FakeSource(std::string deviceId, std::set<FakeSource*>& instances)
		: deviceId(std::move(deviceId)), _instances(instances)
	{
		_instances.insert(this);
	}

	~FakeSource() override { _instances.erase(this); }

	std::string_view TypeId() const override { return "fake"; }
	std::string Label() const override { return "Fake"; }
	void Update() override { ++updateCount; }
	std::string SaveState() const override { return state; }
	std::expected<void, std::string> LoadState(std::string_view json, modules::StateUse) override
	{
		state = json;
		return {};
	}
	std::string ProposeBookmarkName() const override { return ""; }
	dsp::QueueHealth Health() const override { return health; }
	void Close() override { isClosing = true; }
	bool IsClosed() const override { return isClosing && canClose; }

	void Start() override
	{
		if (status.state == modules::SourceState::Stopped)
			status.state = modules::SourceState::Running;
	}
	void Stop() override
	{
		if (status.state == modules::SourceState::Running)
			status.state = modules::SourceState::Stopping;
	}
	modules::SourceStatus GetStatus() const override { return status; }
	modules::FrequencyRange GetTunableRange() const override
	{
		if (!lockHolder.empty())
			return {CenterFrequency() - SampleRate() / 2, CenterFrequency() + SampleRate() / 2};
		const auto [lowest, highest] =
			std::minmax({converter.ToRf(tunerRange.lowest), converter.ToRf(tunerRange.highest)});
		return {lowest - SampleRate() / 2, highest + SampleRate() / 2};
	}
	void Tune(double tunerHz, const dsp::Converter& newConverter) override
	{
		++tuneCount;
		tunerFrequency = std::clamp(tunerHz, tunerRange.lowest, tunerRange.highest);
		converter = newConverter;
	}
	double CenterFrequency() const override { return converter.ToRf(tunerFrequency); }
	double SampleRate() const override { return sampleRate; }
	void SetLock(std::string_view holder) override { lockHolder = holder; }
	std::string DescribeHardware(modules::IqStreamKind stream) const override
	{
		return stream == modules::IqStreamKind::Dsp ? "Fake radio, DSP stream" : "Fake radio";
	}
	dsp::StreamInfo RecordStreamInfo() const override { return recordStreamInfo; }
	dsp::BlockStream& DspStream() override { return dspProducer.Stream(); }
	dsp::BlockStream& RecordStream() override { return _recordProducer.Stream(); }

	// One run with one block on the DSP stream
	void PlayBlock(double centerFrequency)
	{
		dspProducer.BeginRun({.sampleRate = 1000, .maxBlockSamples = 10});
		dspProducer.Publish(
			{.centerFrequency = centerFrequency}, std::vector<std::byte>(10 * sizeof(std::complex<float>)));
		dspProducer.EndRun();
	}

	// A run of the Record stream, as recordStreamInfo says
	void BeginRecordRun() { _recordProducer.BeginRun(recordStreamInfo); }
	bool PublishRecordBlock(const dsp::BlockInfo& info, std::span<const std::byte> bytes)
	{
		return _recordProducer.Publish(info, bytes);
	}
	void EndRecordRun() { _recordProducer.EndRun(); }
	bool IsRecordStreamIdle() const { return _recordProducer.IsIdle(); }

	FakeProducer dspProducer;
	const std::string deviceId;
	std::string state = "{}";
	modules::SourceStatus status;
	dsp::QueueHealth health;
	modules::FrequencyRange tunerRange = {1e6, 6e9};
	double sampleRate = 8e6;
	dsp::StreamInfo recordStreamInfo = {
		.format = dsp::SampleFormat::Ci8, .sampleRate = 8e6, .maxBlockSamples = 1000};
	double tunerFrequency = 0;
	dsp::Converter converter;
	std::string lockHolder;
	int tuneCount = 0;
	int updateCount = 0;
	bool isClosing = false;
	bool canClose = false;

private:
	std::set<FakeSource*>& _instances;
	FakeProducer _recordProducer;
};

class FakeProvider final : public modules::ISourceProvider
{
public:
	FakeProvider(std::set<FakeSource*>& instances, std::vector<modules::SourceDevice> devices)
		: _instances(instances), _devices(std::move(devices))
	{
	}

	std::string_view TypeId() const override { return "fake"; }
	std::string_view Name() const override { return "Fake"; }
	std::vector<modules::SourceDevice> Devices() const override { return _devices; }
	std::unique_ptr<modules::IIqSource> Create(modules::ModuleContext&, std::string_view deviceId) override
	{
		return std::make_unique<FakeSource>(std::string(deviceId), _instances);
	}

private:
	std::set<FakeSource*>& _instances;
	const std::vector<modules::SourceDevice> _devices;
};

// The kinds of sources that an app with one kind of SDR has. The devices are those that are plugged in.
inline modules::ModuleRegistry MakeSources(
	std::set<FakeSource*>& instances, std::vector<modules::SourceDevice> devices = {})
{
	modules::ModuleRegistry registry;
	registry.Add(std::make_unique<FakeProvider>(instances, std::move(devices)));
	registry.Add(std::make_unique<modules::PlayerProvider>());
	return registry;
}

} // namespace test
