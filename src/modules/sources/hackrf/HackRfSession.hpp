// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/FixedString.hpp"
#include "base/RefCounted.hpp"
#include "base/TripleBuffer.hpp"
#include "modules/SourcePipeline.hpp"
#include "modules/sources/hackrf/HackRfControl.hpp"
#include "modules/sources/hackrf/HackRfSettings.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace modules
{

// What a source wants from its device. The control thread works towards the latest one.
struct HackRfRequest
{
	HackRfSettings settings;
	double tunerFrequency = 100e6;
	dsp::Converter converter;

	uint32_t runId = 0; // the last run that has begun in the pipeline
	bool isRunWanted = false;
	dsp::RunEnd end = dsp::RunEnd::Stopped; // how to end the run if it isn't wanted any more
	bool isClosing = false;
};

struct HackRfReport
{
	uint32_t startedRunId = 0; // the last run that has received samples
	uint32_t endedRunId = 0;
	dsp::RunEnd end = dsp::RunEnd::Stopped;
	base::FixedString<128> error; // why the last run couldn't start or ended by itself

	HackRfLosses losses; // of the last run
	bool hasExternalClock = false;
	base::FixedString<32> firmware; // empty: not known yet
};

// The half of a source that works with the device. Its samples go straight into the source's pipeline.
class HackRfSession final : public base::RefCounted, public IHackRfReceiver
{
public:
	HackRfSession(HackRfControl& control, SourcePipeline& pipeline, std::string serialNumber);

	const std::string& SerialNumber() const { return _serialNumber; }

	// Main thread
	void Send(const HackRfRequest& request);
	void FetchReport() { _reportToMain.Fetch(); }
	const HackRfReport& Report() const { return _reportToMain.Get(); }
	// After a request that says it is closing: the device is closed, and the pipeline no longer used
	bool IsReleased() const { return _isReleased; }
	void WaitUntilReleased() const { _isReleased.wait(false); }

	// Control thread
	bool HasOpenDevice() const { return _device != nullptr; }
	// To be called often. False once it is released.
	bool Work();

	// libhackrf's thread
	void Receive(std::span<const std::byte> samples) override;

private:
	// What the samples are marked with
	struct Tuning
	{
		double tunerFrequency = 0;
		dsp::Converter converter;

		bool operator==(const Tuning&) const = default;
		// Another LO only changes what the frequencies are called
		bool HasSameSignal(const Tuning& other) const
		{
			return tunerFrequency == other.tunerFrequency && converter.IsMirroring() == other.converter.IsMirroring();
		}
	};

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
		Tuning tuning; // not for the device, but has to change with it

		// If not, I and Q may also differ from each other in another way
		bool HasSameAdjustment(const DeviceState& other) const
		{
			return filterWidth == other.filterWidth && lnaGain == other.lnaGain && vgaGain == other.vgaGain &&
				preamp == other.preamp;
		}
	};

	static DeviceState DescribeDevice(const HackRfRequest& request);

	void StartRun(const HackRfRequest& request);
	HackRfResult Open();
	HackRfResult Apply(const HackRfRequest& request);
	void SkipBeginning();
	void CheckRun();
	std::expected<HackRfLosses, std::string> ReadLosses();
	void EndRun(dsp::RunEnd end, const std::string& error);
	void ReadFirmware();
	void SendReport() { _reportToMain.Write(_report); }

	HackRfControl& _control;
	SourcePipeline& _pipeline;
	const std::string _serialNumber;
	base::TripleBuffer<HackRfRequest> _requestToControl;
	base::TripleBuffer<HackRfReport> _reportToMain;
	std::atomic<bool> _isReleased = false;

	// Control thread only
	HackRfReport _report;
	uint32_t _runId = 0; // of the latest request
	bool _hasAskedForFirmware = false;
	std::unique_ptr<IHackRfDevice> _device;
	bool _isStreaming = false;
	std::optional<DeviceState> _deviceState; // none: everything has to be set
	uint32_t _ignoredGaps = 0; // from the very beginning of the run
	std::chrono::steady_clock::time_point _nextPoll;

	// From the control thread to libhackrf's
	base::TripleBuffer<Tuning> _tuning;
	std::atomic<bool> _isReadjusted = false;
	std::atomic<bool> _hasNewLosses = false;
	std::atomic<bool> _isSkipping = false;
	std::atomic<bool> _hasReceived = false;

	// libhackrf's thread only, or the control thread while nothing is received
	double _sampleRate = 0;
	uint64_t _receivedSamples = 0;
	std::optional<Tuning> _lastTuning; // of the last block in this run
	bool _isThreadSetUp = false;
};

// No transfer of libhackrf is longer
constexpr int kHackRfTransferSamples = 131'072;

} // namespace modules
