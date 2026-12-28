// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/PatternSuppressor.hpp"
#include "dsp/RealToIqConverter12Bit.hpp"
#include "modules/IIqSource.hpp"
#include "modules/LevelRelay.hpp"
#include "modules/sources/airspy/AirspyControl.hpp"
#include "modules/sources/airspy/AirspySettings.hpp"
#include "modules/sources/sdr/SdrSession.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>

namespace modules
{

class AirspySession;

// What the shared classes have to know about the Airspy R2
struct AirspyTypes
{
	using Settings = AirspySettings;
	using Report = SdrReport;
	using Library = IAirspyLibrary;
	using Device = IAirspyDevice;
	using Control = AirspyControl;
	using Session = AirspySession;

	static constexpr std::string_view kTypeId = "airspy";
	static constexpr std::string_view kName = "Airspy R2";
	static constexpr std::string_view kShortName = "Airspy"; // in messages
	static constexpr bool kHasFirmware = true;
	static constexpr bool kHasUniqueSerialNumbers = true;
	// The voltage stays on the antenna port after a run, and even after ImSDR has quit, unless it is switched off
	static constexpr bool kKeepsBiasTee = true;
	// The tuner's oscillator is above the centre, at 2.5 MS/s with 16x by only 0.98 MHz, and reaches down to 27.66 MHz.
	// Below that, the tuner receives something else without saying so. Officially it goes up to 1750 MHz, but it still
	// locks at 1800.
	static constexpr FrequencyRange kTunerRange = {26.7e6, 1800e6}; // Hz
};

// No transfer of libairspy has more IQ samples. With USB packing, which only very old firmware can't do, they are a
// quarter shorter.
constexpr int kAirspyTransferSamples = 65'536;

// The half of a source that works with the device. It turns the device's real samples into IQ without the lines that the
// device adds, and they go straight into the source's pipeline.
class AirspySession final : public SdrSession<AirspyTypes>, public IAirspyReceiver
{
public:
	AirspySession(AirspyControl& control, SourcePipeline& pipeline, std::string serialNumber)
		: SdrSession(control, pipeline, std::move(serialNumber))
	{
	}

	// Main thread: what arrives at the device's converter. The peak is that since the last call.
	dsp::SignalLevel TakeAdcLevel() { return _adcLevel.Take(); }

	// libairspy's thread. It isn't the one that takes the data from USB: that has a few buffers of its own.
	void Receive(std::span<const int16_t> samples, uint64_t lostSamples) override;
	void ReceivePacked(std::span<const std::byte> bytes, uint64_t lostSamples) override;

protected:
	void OnRunStarting() override;
	SdrResult ApplySettings(const Request& request) override;
	SdrResult StartDevice() override;

private:
	// The settings as the device knows them
	struct DeviceState
	{
		uint32_t sampleRate = 0;
		uint32_t frequency = 0;
		AirspyGains gains;
		bool isLnaAutomatic = false;
		bool isMixerAutomatic = false;
		bool biasTee = false;
		int filterStep = 0;
	};

	static DeviceState DescribeDevice(const Request& request);

	// fill(start, piece) writes the samples from start on into the piece, and returns their level
	template <class Fill>
	void TakeTransfer(size_t sampleCount, uint64_t lostSamples, const Fill& fill);

	// Control thread only
	std::optional<DeviceState> _deviceState; // none: everything has to be set

	LevelRelay _adcLevel; // from libairspy's thread to the main thread
	std::atomic<bool> _shouldSuppressSpurs = false; // from the control thread to libairspy's

	// libairspy's thread only, or the control thread while nothing is received
	dsp::RealToIqConverter12Bit _converter;
	base::AlignedBuffer<int16_t> _piece{dsp::RealToIqConverter12Bit::kPieceSamples}; // of a transfer
	dsp::PatternSuppressor _spurs;
	bool _isSuppressingSpurs = false;
	bool _isFirstTransfer = false;
};

extern template class SdrSession<AirspyTypes>; // in AirspySession.cpp

} // namespace modules
