// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/sources/player/PlayerSource.hpp"

#include <algorithm>
#include <memory>
#include <set>
#include <string>

namespace test
{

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
		if (isLocked)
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
	void SetLock(std::string_view holder) override { isLocked = !holder.empty(); }
	std::string DescribeHardware() const override { return ""; }
	dsp::BlockStream& DspStream() override { return _dspStream; }
	dsp::BlockStream& RecordStream() override { return _recordStream; }

	// One run with one block on the DSP stream
	void PlayBlock(double centerFrequency)
	{
		_dspStream.BeginRun({.sampleRate = 1000, .maxBlockSamples = 10}, _pool);
		{
			const dsp::BlockPool::Reservation reservation = _pool.Reserve(1);
			const base::Ref<dsp::Block> block = _pool.TryAcquire();
			block->Prepare({.centerFrequency = centerFrequency}, dsp::SampleFormat::Cf32, 10);
			_dspStream.Publish(block);
		}
		_dspStream.EndRun(dsp::RunEnd::Stopped);
		_dspStream.ReleaseRun();
	}

	const std::string deviceId;
	std::string state = "default";
	modules::SourceStatus status;
	dsp::QueueHealth health;
	modules::FrequencyRange tunerRange = {1e6, 6e9};
	double sampleRate = 8e6;
	double tunerFrequency = 0;
	dsp::Converter converter;
	bool isLocked = false;
	int tuneCount = 0;
	int updateCount = 0;
	bool isClosing = false;
	bool canClose = false;

private:
	std::set<FakeSource*>& _instances;
	dsp::BlockPool _pool{10 * sizeof(std::complex<float>)};
	dsp::BlockStream _dspStream;
	dsp::BlockStream _recordStream;
};

class FakeProvider final : public modules::ISourceProvider
{
public:
	explicit FakeProvider(std::set<FakeSource*>& instances) : _instances(instances) {}

	std::string_view TypeId() const override { return "fake"; }
	std::string_view Name() const override { return "Fake"; }
	std::vector<modules::SourceDevice> Devices() const override { return {}; }
	std::unique_ptr<modules::IIqSource> Create(modules::ModuleContext&, std::string_view deviceId) override
	{
		return std::make_unique<FakeSource>(std::string(deviceId), _instances);
	}

private:
	std::set<FakeSource*>& _instances;
};

// The kinds of sources that an app with one kind of SDR has
inline modules::ModuleRegistry MakeSources(std::set<FakeSource*>& instances)
{
	modules::ModuleRegistry registry;
	registry.Add(std::make_unique<FakeProvider>(instances));
	registry.Add(std::make_unique<modules::PlayerProvider>());
	return registry;
}

} // namespace test
