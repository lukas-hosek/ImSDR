// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"
#include "modules/SourcePipeline.hpp"
#include "modules/sources/hackrf/HackRfControl.hpp"
#include "modules/sources/hackrf/HackRfSession.hpp"
#include "modules/sources/hackrf/HackRfSettings.hpp"

#include <memory>
#include <string>

namespace modules
{

// Receives with a HackRF. This half keeps the settings and the state; the session works with the device.
class HackRfSource final : public IIqSource
{
public:
	static constexpr std::string_view kTypeId = "hackrf";

	// The control has to outlive the source
	HackRfSource(HackRfControl& control, std::string serialNumber);
	~HackRfSource() override; // waits for the device, unless IsClosed() is already true

	const HackRfSettings& Settings() const { return _request.settings; }
	// What interrupts the samples is ignored while the source is locked
	void SetSettings(const HackRfSettings& settings);
	const std::string& SerialNumber() const { return _session->SerialNumber(); }
	const std::string& LockHolder() const { return _lockHolder; }
	const HackRfReport& Report() const { return _session->Report(); } // as of the last Update()
	// What arrives at the device's converter. The peak is that since the Update() before. Zero while nothing arrives.
	const dsp::SignalLevel& AdcLevel() const { return _adcLevel; }

	std::string_view TypeId() const override { return kTypeId; }
	std::string Label() const override { return "HackRF One"; }
	void Update() override;
	std::string SaveState() const override;
	std::expected<void, std::string> LoadState(std::string_view json, StateUse use) override;
	std::string ProposeBookmarkName() const override;
	dsp::QueueHealth Health() const override { return _pipeline.Health(); }
	void Close() override;
	bool IsClosed() const override { return _pipeline.IsClosed() && _session->IsReleased(); }

	void Start() override;
	void Stop() override;
	SourceStatus GetStatus() const override { return _status; }
	FrequencyRange GetTunableRange() const override;
	void Tune(double tunerHz, const dsp::Converter& converter) override;
	double CenterFrequency() const override { return _request.converter.ToRf(_request.tunerFrequency); }
	double SampleRate() const override { return Settings().sampleRate / Settings().decimation; }
	dsp::StreamInfo RecordStreamInfo() const override;
	void SetLock(std::string_view holder) override { _lockHolder = holder; }
	std::string DescribeHardware(IqStreamKind stream) const override;
	dsp::BlockStream& DspStream() override { return _pipeline.DspStream(); }
	dsp::BlockStream& RecordStream() override { return _pipeline.RecordStream(); }

private:
	dsp::StreamInfo RawStreamInfo() const;
	void BeginRun();
	void RequestEnd(dsp::RunEnd end);
	void HandleRunEnd();
	void UpdateStatus();
	void Send() { _session->Send(_request); }

	HackRfControl& _control;
	std::string _lockHolder;
	SourceStatus _status;
	dsp::SignalLevel _adcLevel;
	HackRfRequest _request;
	bool _isRestarting = false; // the run ends only to begin again with another rate
	bool _isClosing = false;

	SourcePipeline _pipeline;
	const base::Ref<HackRfSession> _session; // shared with the control thread
};

// Offers every HackRF that is plugged in
class HackRfProvider final : public ISourceProvider
{
public:
	explicit HackRfProvider(std::unique_ptr<IHackRfLibrary> library) : _control(std::move(library)) {}

	std::string_view TypeId() const override { return HackRfSource::kTypeId; }
	std::string_view Name() const override { return "HackRF One"; }
	std::vector<SourceDevice> Devices() const override;
	std::unique_ptr<IIqSource> Create(ModuleContext& context, std::string_view deviceId) override;

private:
	HackRfControl _control;
};

} // namespace modules
