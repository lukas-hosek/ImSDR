// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/airspy/IAirspyLibrary.hpp"
#include "support/FakeSdr.hpp"

#include <random>

namespace test
{

class AirspyDesk final : public SdrDesk
{
public:
	AirspyDesk(std::vector<std::string> plugged, std::string firmware = "1.0.0-rc10-6")
		: SdrDesk(std::move(plugged)), firmware(std::move(firmware))
	{
	}

	const std::string firmware;
	std::atomic<int> transfersToLose = 0; // the next ones
	// If there is one, it counts what the app allocates while it takes a transfer, except for the first one of a run
	uint64_t (*countAllocations)() = nullptr;
	std::atomic<uint64_t> allocationCount = 0;
};

// Sends transfers much shorter than the real one's, so that tests are quick
class FakeAirspyDevice final : public FakeSdrDevice<modules::IAirspyDevice, AirspyDesk>
{
public:
	static constexpr int kTransferSamples = 2048; // real ones, so half as many IQ samples
	static constexpr int16_t kPeak = 16384;

	FakeAirspyDevice(AirspyDesk& desk, std::string serialNumber) : FakeSdrDevice(desk, std::move(serialNumber)) {}
	~FakeAirspyDevice() override { Stop(); }

	// Noise that is the same in every run. The first sample is the highest one.
	static std::vector<int16_t> Transfer(int number)
	{
		std::minstd_rand random(static_cast<uint32_t>(number + 1));
		std::vector<int16_t> samples(kTransferSamples);
		std::ranges::generate(samples, [&random] { return static_cast<int16_t>(random() % (2 * kPeak) - kPeak); });
		samples[0] = kPeak;
		return samples;
	}

	std::expected<std::string, std::string> ReadFirmwareVersion() override { return _desk.firmware; }

	modules::SdrResult SetSampleRate(uint32_t hz) override { return Set("rate", std::to_string(hz)); }
	modules::SdrResult SetFrequency(uint32_t hz) override
	{
		std::this_thread::sleep_for(kTuningTime);
		return Set("frequency", std::to_string(hz));
	}
	modules::SdrResult SetLnaGain(int step) override { return Set("lna", std::to_string(step)); }
	modules::SdrResult SetMixerGain(int step) override { return Set("mixer", std::to_string(step)); }
	modules::SdrResult SetVgaGain(int step) override { return Set("vga", std::to_string(step)); }
	modules::SdrResult SetLnaAutomatic(bool isOn) override { return Switch("auto-lna", isOn); }
	modules::SdrResult SetMixerAutomatic(bool isOn) override { return Switch("auto-mixer", isOn); }
	modules::SdrResult SetBiasTee(bool isOn) override { return Switch("bias-t", isOn); }

	modules::SdrResult Start(modules::IAirspyReceiver& receiver) override
	{
		return StartSending([this, &receiver, lostCount = 0](int number) mutable
		{
			const int newlyLost = _desk.transfersToLose.exchange(0);
			lostCount += newlyLost;
			const std::vector<int16_t> samples = Transfer(number + lostCount);
			const bool isCounting = number > 0 && _desk.countAllocations != nullptr;
			const uint64_t before = isCounting ? _desk.countAllocations() : 0;
			receiver.Receive(samples, static_cast<uint64_t>(newlyLost) * kTransferSamples);
			_desk.allocationCount += isCounting ? _desk.countAllocations() - before : 0;
		});
	}

	modules::SdrResult SetFilter(int step) override { return Set("filter", std::to_string(step)); }

private:
	modules::SdrResult Switch(const std::string& name, bool isOn) { return Set(name, isOn ? "on" : "off"); }
};

class FakeAirspyLibrary final
	: public FakeSdrLibrary<modules::IAirspyLibrary, modules::IAirspyDevice, FakeAirspyDevice, AirspyDesk>
{
public:
	explicit FakeAirspyLibrary(AirspyDesk& desk) : FakeSdrLibrary(desk, "Airspy R2") {}
};

} // namespace test
