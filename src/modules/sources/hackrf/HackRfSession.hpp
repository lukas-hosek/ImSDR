// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"
#include "modules/sources/hackrf/HackRfControl.hpp"
#include "modules/sources/hackrf/HackRfSettings.hpp"
#include "modules/sources/sdr/SdrSession.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>

namespace modules
{

class HackRfSession;

struct HackRfReport : SdrReport
{
	HackRfLosses losses; // of the last run
	bool hasExternalClock = false;
};

// What the shared classes have to know about the HackRF
struct HackRfTypes
{
	using Settings = HackRfSettings;
	using Report = HackRfReport;
	using Library = IHackRfLibrary;
	using Device = IHackRfDevice;
	using Control = HackRfControl;
	using Session = HackRfSession;

	static constexpr std::string_view kTypeId = "hackrf";
	static constexpr std::string_view kName = "HackRF One";
	static constexpr std::string_view kShortName = "HackRF"; // in messages
	static constexpr bool kHasFirmware = true;
	static constexpr bool kHasUniqueSerialNumbers = true;
	// The voltage stays on the antenna port after a run, and even after ImSDR has quit, unless it is switched off
	static constexpr bool kKeepsBiasTee = false;
	static constexpr FrequencyRange kTunerRange = {1e6, 6e9}; // Hz
};

// The half of a source that works with the device. Its samples go straight into the source's pipeline.
class HackRfSession final : public SdrSession<HackRfTypes>, public IHackRfReceiver
{
public:
	HackRfSession(HackRfControl& control, SourcePipeline& pipeline, std::string serialNumber)
		: SdrSession(control, pipeline, std::move(serialNumber))
	{
	}

	// libhackrf's thread
	void Receive(std::span<const std::byte> samples) override;

protected:
	void OnDeviceOpened() override;
	void OnRunStarting() override;
	SdrResult ApplySettings(const Request& request) override;
	SdrResult StartDevice() override { return Device().Start(*this); }
	void OnRunStarted() override;
	void Poll() override;
	void MarkBlock(dsp::BlockInfo& info) override;

private:
	// The settings as the device knows them
	struct DeviceState
	{
		double sampleRate = 0;
		uint32_t filterWidth = 0;
		uint64_t frequency = 0;
		int lnaGain = 0;
		int vgaGain = 0;
		bool preamp = false;
		bool biasTee = false;

		// If not, I and Q may also differ from each other in another way
		bool HasSameAdjustment(const DeviceState& other) const
		{
			return filterWidth == other.filterWidth && lnaGain == other.lnaGain && vgaGain == other.vgaGain &&
				preamp == other.preamp;
		}
	};

	static DeviceState DescribeDevice(const Request& request);

	std::expected<HackRfLosses, std::string> ReadLosses();

	// Control thread only
	std::optional<DeviceState> _deviceState; // none: everything has to be set
	uint32_t _ignoredGaps = 0; // from the very beginning of the run

	// From the control thread to libhackrf's
	std::atomic<bool> _isReadjusted = false;
	std::atomic<bool> _hasNewLosses = false;
	std::atomic<bool> _isSkipping = false;
	std::atomic<bool> _hasReceived = false;

	// libhackrf's thread only, or the control thread while nothing is received
	bool _isThreadSetUp = false;
};

extern template class SdrSession<HackRfTypes>; // in HackRfSession.cpp

// No transfer of libhackrf is longer
constexpr int kHackRfTransferSamples = 131'072;

} // namespace modules
