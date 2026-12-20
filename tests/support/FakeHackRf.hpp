// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/hackrf/IHackRfLibrary.hpp"
#include "support/FakeSdr.hpp"

#include <format>

namespace test
{

class HackRfDesk final : public SdrDesk
{
public:
	using SdrDesk::SdrDesk;

	void SetLosses(const modules::HackRfLosses& losses)
	{
		const std::scoped_lock lock(_lossesMutex);
		_losses = losses;
	}

	modules::HackRfLosses Losses() const
	{
		const std::scoped_lock lock(_lossesMutex);
		return _losses;
	}

	std::atomic<int> lossesReadCount = 0;

private:
	mutable std::mutex _lossesMutex;
	modules::HackRfLosses _losses;
};

// Sends transfers much shorter than the real one's, so that tests are quick. The first byte of each is its number, all
// others are the frequency to which the device was tuned, in units of 100 MHz.
class FakeHackRfDevice final : public FakeSdrDevice<modules::IHackRfDevice, HackRfDesk>
{
public:
	static constexpr int kTransferSamples = 1024;

	FakeHackRfDevice(HackRfDesk& desk, std::string serialNumber) : FakeSdrDevice(desk, std::move(serialNumber)) {}
	~FakeHackRfDevice() override { Stop(); }

	std::expected<std::string, std::string> ReadFirmwareVersion() override { return "2026.01.1"; }
	std::expected<bool, std::string> HasExternalClock() override { return true; }
	std::expected<modules::HackRfLosses, std::string> ReadLosses() override
	{
		++_desk.lossesReadCount;
		return _desk.Losses();
	}

	modules::HackRfResult SetSampleRate(double hz) override { return Set("rate", std::format("{:.1f}", hz)); }
	modules::HackRfResult SetFilterWidth(uint32_t hz) override { return Set("filter", std::to_string(hz)); }
	modules::HackRfResult SetFrequency(uint64_t hz) override
	{
		std::this_thread::sleep_for(kTuningTime);
		_frequencyByte = static_cast<std::byte>(hz / 100'000'000);
		return Set("frequency", std::to_string(hz));
	}
	modules::HackRfResult SetLnaGain(int db) override { return Set("lna", std::to_string(db)); }
	modules::HackRfResult SetVgaGain(int db) override { return Set("vga", std::to_string(db)); }
	modules::HackRfResult SetPreamp(bool isOn) override { return Set("preamp", isOn ? "on" : "off"); }
	modules::HackRfResult SetBiasTee(bool isOn) override { return Set("bias-t", isOn ? "on" : "off"); }

	modules::HackRfResult Start(modules::IHackRfReceiver& receiver) override
	{
		return StartSending([this, &receiver](int number)
		{
			std::vector<std::byte> samples(kTransferSamples * 2, _frequencyByte.load());
			samples[0] = static_cast<std::byte>(number);
			receiver.Receive(samples);
		});
	}

private:
	std::atomic<std::byte> _frequencyByte = std::byte(0);
};

class FakeHackRfLibrary final
	: public FakeSdrLibrary<modules::IHackRfLibrary, modules::IHackRfDevice, FakeHackRfDevice, HackRfDesk>
{
public:
	explicit FakeHackRfLibrary(HackRfDesk& desk) : FakeSdrLibrary(desk, "HackRF One") {}
};

} // namespace test
