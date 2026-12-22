// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"
#include "modules/sources/rtlsdr/RtlSdrControl.hpp"
#include "modules/sources/rtlsdr/RtlSdrLossMeter.hpp"
#include "modules/sources/rtlsdr/RtlSdrSettings.hpp"
#include "modules/sources/sdr/SdrSession.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>

namespace modules
{

class RtlSdrSession;

struct RtlSdrReport : SdrReport
{
	base::FixedString<16> tuner; // "R820T". Empty until the device was opened for the first time.
};

// What the shared classes have to know about the RTL-SDR
struct RtlSdrTypes
{
	using Settings = RtlSdrSettings;
	using Report = RtlSdrReport;
	using Library = IRtlSdrLibrary;
	using Device = IRtlSdrDevice;
	using Control = RtlSdrControl;
	using Session = RtlSdrSession;

	static constexpr std::string_view kTypeId = "rtlsdr";
	static constexpr std::string_view kName = "RTL-SDR";
	static constexpr std::string_view kShortName = "RTL-SDR"; // in messages
	static constexpr bool kHasFirmware = false;
	// Below, the tuner receives other frequencies than those it is asked for. Above, it soon stops working.
	static constexpr FrequencyRange kTunerRange = {26.5e6, 1766e6}; // Hz
};

constexpr int kRtlSdrTransferSamples = 16'384;

// The half of a source that works with the device, whose samples go straight into the source's pipeline
class RtlSdrSession final : public SdrSession<RtlSdrTypes>, public IRtlSdrReceiver
{
public:
	RtlSdrSession(RtlSdrControl& control, SourcePipeline& pipeline, std::string serialNumber)
		: SdrSession(control, pipeline, std::move(serialNumber))
	{
	}

	// Any thread: how often samples were lost since the last run began, and the longest time without any
	uint32_t LossCount() const { return _lossCount.load(std::memory_order_relaxed); }
	double LongestLoss() const { return _longestLoss.load(std::memory_order_relaxed); } // seconds

	// The device's thread
	void Receive(std::span<const uint8_t> samples, std::chrono::steady_clock::time_point arrival) override;

protected:
	void OnDeviceOpened() override;
	void OnRunStarting() override;
	SdrResult ApplySettings(const Request& request) override;
	SdrResult StartDevice() override { return Device().Start(*this); }
	void OnRunEnded() override;

private:
	// The settings as the device knows them
	struct DeviceState
	{
		uint32_t frequency = 0;
		uint32_t sampleRate = 0;
		uint32_t filter = 0;
		int gain = 0;
		bool biasTee = false;
	};

	static DeviceState DescribeDevice(const Request& request);
	SdrResult Tune(const Request& request, uint32_t frequency);

	// Control thread only
	std::optional<DeviceState> _deviceState; // none: everything has to be set
	std::chrono::duration<double> _tuningTime = {}; // of the last call

	std::atomic<uint32_t> _lossCount = 0;
	std::atomic<double> _longestLoss = 0;

	// The device's thread only, or the control thread while nothing is received
	RtlSdrLossMeter _lossMeter{RtlSdrSettings().sampleRate};
	int _transfersToSkip = 0;
};

extern template class SdrSession<RtlSdrTypes>; // in RtlSdrSession.cpp

} // namespace modules
