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
	bool hasSpurs = false; // it receives only a little noise, and adds a pattern of its own, as the real one does
	std::atomic<int> samplesToLose = 0; // real ones that are missing before the next transfer, without a word
	bool canPack = true; // its firmware can send 12 bits per sample
	// Real ones, so half as many IQ samples. The device sends 98,304, but fewer make the tests quicker.
	static constexpr int kShortTransfer = 2048;
	int transferSamples = kShortTransfer;
	std::atomic<double> ppm = 0; // how much too fast its clock runs
	// If there is one, it counts what the app allocates while it takes a transfer, except for the first one of a run
	uint64_t (*countAllocations)() = nullptr;
	std::atomic<uint64_t> allocationCount = 0;
};

class FakeAirspyDevice final : public FakeSdrDevice<modules::IAirspyDevice, AirspyDesk>
{
public:
	static constexpr int16_t kPeak = 16384;

	FakeAirspyDevice(AirspyDesk& desk, std::string serialNumber) : FakeSdrDevice(desk, std::move(serialNumber)) {}
	~FakeAirspyDevice() override { Stop(); }

	// Noise that is the same in every run, with 12 bits. The first sample is the highest one. In a long transfer,
	// the noise gets weaker towards the end, so that the level depends on every part.
	static std::vector<int16_t> Transfer(int number, int sampleCount)
	{
		std::minstd_rand random(static_cast<uint32_t>(number + 1));
		std::vector<int16_t> samples(static_cast<size_t>(sampleCount));
		for (int i = 0; i < sampleCount; ++i)
		{
			const int value = (static_cast<int>(random() % (2 * kPeak)) - kPeak) / (1 + i / AirspyDesk::kShortTransfer);
			samples[static_cast<size_t>(i)] = static_cast<int16_t>(value / 16 * 16);
		}
		samples[0] = kPeak;
		return samples;
	}

	static constexpr size_t kSpurPeriod = 12'288;

	// It is much stronger than the noise, and has every frequency. place is where in the pattern the transfer begins.
	static std::vector<int16_t> TransferWithSpurs(int number, size_t place, int sampleCount)
	{
		static const std::vector<int> kPattern = []
		{
			std::minstd_rand random(1);
			std::vector<int> pattern(kSpurPeriod);
			for (int& value : pattern)
				value = static_cast<int>(random() % 31) - 15;
			return pattern;
		}();
		std::minstd_rand random(static_cast<uint32_t>(number + 1));
		std::vector<int16_t> samples(static_cast<size_t>(sampleCount));
		for (size_t i = 0; i < samples.size(); ++i)
			samples[i] =
				static_cast<int16_t>(16 * (kPattern[(place + i) % kSpurPeriod] + static_cast<int>(random() % 5) - 2));
		return samples;
	}

	// As the device does it: the upper 12 bits of each sample, the highest first, in 32-bit words
	static std::vector<std::byte> Pack(const std::vector<int16_t>& samples)
	{
		std::vector<std::byte> bytes(samples.size() / 2 * 3);
		for (size_t bit = 0; bit < 12 * samples.size(); ++bit)
		{
			const int value = samples[bit / 12] / 16 + 2048;
			if (value >> (11 - bit % 12) & 1)
				bytes[bit / 8 ^ 3] |= std::byte{0x80} >> bit % 8;
		}
		return bytes;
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
			_spurPlace += static_cast<size_t>(newlyLost * _desk.transferSamples + _desk.samplesToLose.exchange(0));
			const std::vector<int16_t> samples = _desk.carrier > 0 ? CarrierTransfer()
				: _desk.hasSpurs ? TransferWithSpurs(number, _spurPlace, _desk.transferSamples)
				: Transfer(number + lostCount, _desk.transferSamples);
			_spurPlace += samples.size();
			const std::vector<std::byte> packed = Pack(samples);
			const bool isCounting = number > 0 && _desk.countAllocations != nullptr;
			const uint64_t before = isCounting ? _desk.countAllocations() : 0;
			const uint64_t lostSamples = static_cast<uint64_t>(newlyLost) * static_cast<size_t>(_desk.transferSamples);
			if (_desk.canPack)
				receiver.ReceivePacked(packed, lostSamples);
			else
				receiver.Receive(samples, lostSamples);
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
		std::vector<int16_t> samples(static_cast<size_t>(_desk.transferSamples));
		for (int16_t& sample : samples)
		{
			const double value = kPeak * std::cos(2 * std::numbers::pi * _carrierPhase);
			sample = static_cast<int16_t>(16 * std::lround(value / 16));
			_carrierPhase = std::remainder(_carrierPhase + turnsPerSample, 1.0);
		}
		return samples;
	}

	std::atomic<uint32_t> _sampleRate = 0;
	std::atomic<uint32_t> _frequency = 0;
	double _carrierPhase = 0; // in turns, of the next sample
	size_t _spurPlace = 0; // of the next sample
};

class FakeAirspyLibrary final
	: public FakeSdrLibrary<modules::IAirspyLibrary, modules::IAirspyDevice, FakeAirspyDevice, AirspyDesk>
{
public:
	explicit FakeAirspyLibrary(AirspyDesk& desk) : FakeSdrLibrary(desk, "Airspy R2") {}
};

} // namespace test
