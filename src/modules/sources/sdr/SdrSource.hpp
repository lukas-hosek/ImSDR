// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"
#include "modules/SourcePipeline.hpp"
#include "modules/sources/sdr/SdrSession.hpp"

#include <cstdint>
#include <string>

namespace modules
{

// Receives with an SDR. This half keeps the settings and the state; the session works with the device. What differs
// between the kinds of SDR is in Types, and in the virtual methods. The methods that aren't here are in SdrSource.inl.
template <class Types>
class SdrSource : public IIqSource
{
public:
	static constexpr std::string_view kTypeId = Types::kTypeId;

	~SdrSource() override; // waits for the device, unless IsClosed() is already true

	const typename Types::Settings& Settings() const { return _request.settings; }
	// What interrupts the samples is ignored while the source is locked
	void SetSettings(const typename Types::Settings& settings);
	const std::string& SerialNumber() const { return _session->SerialNumber(); }
	const std::string& LockHolder() const { return _lockHolder; }
	const typename Types::Report& Report() const { return _session->Report(); } // as of the last Update()
	// What arrives at the device's converter. The peak is that since the Update() before. Zero while nothing arrives.
	const dsp::SignalLevel& AdcLevel() const { return _adcLevel; }

	std::string_view TypeId() const override { return kTypeId; }
	std::string Label() const override { return std::string(Types::kName); }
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
	double CenterFrequency() const override { return ToRf(_request.tunerFrequency); }
	double SampleRate() const override { return Settings().sampleRate / Settings().decimation; }
	dsp::StreamInfo RecordStreamInfo() const override;
	void SetLock(std::string_view holder) override { _lockHolder = holder; }
	std::string DescribeHardware(IqStreamKind stream) const override;
	dsp::BlockStream& DspStream() override { return _pipeline.DspStream(); }
	dsp::BlockStream& RecordStream() override { return _pipeline.RecordStream(); }

protected:
	// The control has to outlive the source
	SdrSource(typename Types::Control& control, std::string serialNumber);

	double TunerFrequency() const { return _request.tunerFrequency; }
	double ToRf(double tunerHz) const { return _request.converter.ToRf(tunerHz); }
	SourcePipeline& Pipeline() { return _pipeline; }
	typename Types::Session& Session() { return *_session; }
	const typename Types::Session& Session() const { return *_session; }

	// With every value at one of those that the hardware has
	virtual typename Types::Settings Limit(const typename Types::Settings& settings) const = 0;
	// Those that interrupt the samples or change what they mean, besides the sample rate, the decimation and the PPM
	virtual void KeepLocked(typename Types::Settings& next, const typename Types::Settings& last) const = 0;
	// Whether the device can't go from one frequency to the other while it receives
	virtual bool NeedsNewRun(double oldTunerHz, double newTunerHz) const;
	virtual void OnSettingsChanged() {}
	virtual dsp::StreamInfo RawStreamInfo() const = 0; // as the session delivers it
	// How far the centre of what the decimation keeps is above that of the device's span, in Hz
	virtual double KeptCenter() const { return 0; }
	virtual base::FixedString<96> DescribeDevice() const; // "HackRF One · fw 2026.01.1"
	virtual std::string DescribeSettings(IqStreamKind stream) const = 0; // "LNA 24 dB, VGA 30 dB"
	virtual dsp::SignalLevel TakeAdcLevel() { return _pipeline.TakeRawLevel(); }

private:
	void BeginRun();
	void SendWithNewRun();
	void RequestEnd(dsp::RunEnd end);
	void HandleRunEnd();
	void UpdateStatus();
	void ForgetBiasTee();
	void Send() { _session->Send(_request); }

	typename Types::Control& _control;
	std::string _lockHolder;
	SourceStatus _status;
	dsp::SignalLevel _adcLevel;
	typename Types::Session::Request _request;
	bool _isRestarting = false; // the run ends only to begin again with something that can't change during one
	bool _isClosing = false;
	uint32_t _knownChangeCount; // of the devices that are plugged in

	SourcePipeline _pipeline;
	const base::Ref<typename Types::Session> _session; // shared with the control thread
};

} // namespace modules
