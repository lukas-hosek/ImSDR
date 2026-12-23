// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/airspy/IAirspyLibrary.hpp"
#include "support/FakeSdr.hpp"

#include <cmath>
#include <numbers>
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
	// Hz at the tuner's input. Unless it is 0, the device receives a carrier there instead of noise, with half of the
	// converter's full scale.
	std::atomic<double> carrier = 0;
	std::atomic<double> ppm = 0; // how much too fast its clock runs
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

	modules::SdrResult SetSampleRate(uint32_t hz) override
	{
		_sampleRate = hz;
		return Set("rate", std::to_string(hz));
	}

	modules::SdrResult SetFrequency(uint32_t hz) override
	{
		std::this_thread::sleep_for(kTuningTime);
		_frequency = hz;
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
			const std::vector<int16_t> samples = _desk.carrier > 0 ? CarrierTransfer() : Transfer(number + lostCount);
			const bool isCounting = number > 0 && _desk.countAllocations != nullptr;
			const uint64_t before = isCounting ? _desk.countAllocations() : 0;
			receiver.Receive(samples, static_cast<uint64_t>(newlyLost) * kTransferSamples);
			_desk.allocationCount += isCounting ? _desk.countAllocations() - before : 0;
		});
	}

	modules::SdrResult SetFilter(int step) override { return Set("filter", std::to_string(step)); }

private:
	modules::SdrResult Switch(const std::string& name, bool isOn) { return Set(name, isOn ? "on" : "off"); }

	// As the tuner delivers it: its oscillator is at the upper edge of the span, and the converter gets the difference.
	// One clock drives both, and its error makes everything faster by the same part.
	std::vector<int16_t> CarrierTransfer()
	{
		const double clock = 1 + _desk.ppm * 1e-6;
		const double oscillator = (_frequency + _sampleRate / 2.0) * clock;
		const double turnsPerSample = (oscillator - _desk.carrier) / (2.0 * _sampleRate * clock);
		std::vector<int16_t> samples(kTransferSamples);
		for (int16_t& sample : samples)
		{
			sample = static_cast<int16_t>(std::lround(kPeak * std::cos(2 * std::numbers::pi * _carrierPhase)));
			_carrierPhase = std::remainder(_carrierPhase + turnsPerSample, 1.0);
		}
		return samples;
	}

	std::atomic<uint32_t> _sampleRate = 0;
	std::atomic<uint32_t> _frequency = 0;
	double _carrierPhase = 0; // in turns, of the next sample
};

class FakeAirspyLibrary final
	: public FakeSdrLibrary<modules::IAirspyLibrary, modules::IAirspyDevice, FakeAirspyDevice, AirspyDesk>
{
public:
	explicit FakeAirspyLibrary(AirspyDesk& desk) : FakeSdrLibrary(desk, "Airspy R2") {}
};

} // namespace test
