// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/rtlsdr/RtlSdrLibrary.hpp"
#include "support/FakeSdr.hpp"

namespace test
{

class RtlSdrDesk final : public SdrDesk
{
public:
	using SdrDesk::SdrDesk;

	// What every stick here has
	std::string chip = "R820T";
	std::string manufacturer = "Realtek";
	std::string product = "RTL2838UHIDIR";

	// Of a call that tunes: the samples come from the new frequency somewhere in the middle
	std::chrono::milliseconds timeUntilTuned{3};
	std::chrono::milliseconds timeAfterTuned{0};
	std::chrono::milliseconds timeToWakeUp{0}; // after a pause
	// Every byte of a transfer is then the frequency in MHz at which it was received
	bool isSendingFrequency = false;

	std::atomic<int> transfersToLose = 0; // the next ones
	// If there is one, it counts what the app allocates while it takes a transfer, except for the first one of a run
	uint64_t (*countAllocations)() = nullptr;
	std::atomic<uint64_t> allocationCount = 0;
};

// Sends transfers much shorter than the real one's, so that tests are quick. Their times say that they came at the
// right rate, whatever the PC was busy with.
class FakeRtlSdrDevice final : public FakeSdrDevice<modules::IRtlSdrDevice, RtlSdrDesk>
{
public:
	static constexpr int kTransferSamples = 4096;
	static constexpr auto kPause = std::chrono::milliseconds(50); // shorter than the real one, as the tests are

	FakeRtlSdrDevice(RtlSdrDesk& desk, std::string serialNumber)
		: FakeSdrDevice(desk, std::move(serialNumber)),
		  _tuner(*modules::IdentifyRtlSdrTuner(desk.chip, desk.manufacturer, desk.product))
	{
	}
	~FakeRtlSdrDevice() override { Stop(); }

	// Each has other bytes, up to 256 of them in a row
	static std::vector<uint8_t> Transfer(int number)
	{
		std::vector<uint8_t> samples(2 * kTransferSamples);
		for (size_t i = 0; i < samples.size(); ++i)
			samples[i] = static_cast<uint8_t>(static_cast<size_t>(number) + i / 8);
		return samples;
	}

	const modules::RtlSdrTuner& Tuner() const override { return _tuner; }

	void WakeUp() override
	{
		if (std::chrono::steady_clock::now() - _lastCall > kPause)
			std::this_thread::sleep_for(_desk.timeToWakeUp);
		_lastCall = std::chrono::steady_clock::now();
	}
	modules::SdrResult SetFrequency(uint32_t hz) override
	{
		WakeUp();
		std::this_thread::sleep_for(_desk.timeUntilTuned);
		_frequency = hz;
		std::this_thread::sleep_for(_desk.timeAfterTuned);
		_lastCall = std::chrono::steady_clock::now();
		return Set("frequency", std::to_string(hz));
	}
	modules::SdrResult SetSampleRate(uint32_t hz) override
	{
		_sampleRate = hz;
		return Set("rate", std::to_string(hz));
	}
	modules::SdrResult SetDirectSampling(bool isOn) override { return Set("direct-sampling", isOn ? "on" : "off"); }
	modules::SdrResult SetFilter(uint32_t hz) override { return Set("filter", std::to_string(hz)); }
	modules::SdrResult SetGain(int tenthsOfDb) override { return Set("gain", std::to_string(tenthsOfDb)); }
	modules::SdrResult SetBiasTee(bool isOn) override { return Set("bias-t", isOn ? "on" : "off"); }

	modules::SdrResult Start(modules::IRtlSdrReceiver& receiver) override
	{
		return StartSending([this, &receiver, lostCount = 0](int number) mutable
		{
			lostCount += _desk.transfersToLose.exchange(0);
			std::vector<uint8_t> samples = Transfer(number + lostCount);
			if (_desk.isSendingFrequency)
				std::ranges::fill(samples, static_cast<uint8_t>(_frequency / 1'000'000));
			const std::chrono::duration<double> sinceBegin((number + lostCount + 1.0) * kTransferSamples / _sampleRate);
			const bool isCounting = number > 0 && _desk.countAllocations != nullptr;
			const uint64_t before = isCounting ? _desk.countAllocations() : 0;
			receiver.Receive(samples, std::chrono::steady_clock::time_point() +
				std::chrono::duration_cast<std::chrono::steady_clock::duration>(sinceBegin));
			_desk.allocationCount += isCounting ? _desk.countAllocations() - before : 0;
		});
	}

private:
	const modules::RtlSdrTuner _tuner;
	double _sampleRate = 0;
	std::atomic<uint32_t> _frequency = 0;
	std::chrono::steady_clock::time_point _lastCall;
};

class FakeRtlSdrLibrary final
	: public FakeSdrLibrary<modules::IRtlSdrLibrary, modules::IRtlSdrDevice, FakeRtlSdrDevice, RtlSdrDesk>
{
public:
	explicit FakeRtlSdrLibrary(RtlSdrDesk& desk) : FakeSdrLibrary(desk, "RTL-SDR"), _rtlSdrDesk(desk) {}

	std::expected<std::unique_ptr<modules::IRtlSdrDevice>, std::string> Open(const std::string& serialNumber) override
	{
		return modules::IdentifyRtlSdrTuner(_rtlSdrDesk.chip, _rtlSdrDesk.manufacturer, _rtlSdrDesk.product)
			.and_then([&](const modules::RtlSdrTuner&) { return FakeSdrLibrary::Open(serialNumber); });
	}

private:
	const RtlSdrDesk& _rtlSdrDesk;
};

} // namespace test
