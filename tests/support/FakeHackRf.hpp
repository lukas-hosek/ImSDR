// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/hackrf/IHackRfLibrary.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace test
{

// The hardware on the desk, for the tests: what is plugged in, what goes wrong, and what the app did with it.
// Shared by the test and the fake library, on any thread.
class HackRfDesk final
{
public:
	explicit HackRfDesk(std::vector<std::string> plugged) : _plugged(std::move(plugged)) {}

	void Plug(const std::string& serialNumber)
	{
		const std::scoped_lock lock(_mutex);
		_plugged.push_back(serialNumber);
	}

	void Unplug(const std::string& serialNumber)
	{
		const std::scoped_lock lock(_mutex);
		std::erase(_plugged, serialNumber);
	}

	bool IsPlugged(const std::string& serialNumber) const
	{
		const std::scoped_lock lock(_mutex);
		return std::ranges::contains(_plugged, serialNumber);
	}

	std::vector<std::string> Plugged() const
	{
		const std::scoped_lock lock(_mutex);
		return _plugged;
	}

	// Calls with this name fail until it is empty again
	void FailAt(const std::string& name)
	{
		const std::scoped_lock lock(_mutex);
		_failingCall = name;
	}

	// True if the call works
	bool Call(const std::string& name, const std::string& value = "")
	{
		isInCall = true;
		while (areCallsHeld)
			std::this_thread::sleep_for(std::chrono::microseconds(100));
		isInCall = false;
		const std::scoped_lock lock(_mutex);
		_calls.push_back(value.empty() ? name : name + " " + value);
		return name != _failingCall;
	}

	// All calls since the last time, except those that only ask for something
	std::vector<std::string> TakeCalls()
	{
		const std::scoped_lock lock(_mutex);
		return std::exchange(_calls, {});
	}

	void SetLosses(const modules::HackRfLosses& losses)
	{
		const std::scoped_lock lock(_mutex);
		_losses = losses;
	}

	modules::HackRfLosses Losses() const
	{
		const std::scoped_lock lock(_mutex);
		return _losses;
	}

	void AddSendTime()
	{
		const std::scoped_lock lock(_mutex);
		_sendTimes.push_back(std::chrono::system_clock::now());
	}

	// When the app was finished with each transfer, since the device was started last
	std::vector<std::chrono::system_clock::time_point> SendTimes() const
	{
		const std::scoped_lock lock(_mutex);
		return _sendTimes;
	}

	void ClearSendTimes()
	{
		const std::scoped_lock lock(_mutex);
		_sendTimes.clear();
	}

	std::atomic<bool> hasStalled = false; // the device is there, but sends nothing more
	std::atomic<bool> areCallsHeld = false; // calls don't return, until this is false again
	std::atomic<bool> isInCall = false;
	std::atomic<int> openCount = 0; // devices that are open now
	std::atomic<int> lossesReadCount = 0;

private:
	mutable std::mutex _mutex;
	std::vector<std::string> _plugged;
	std::string _failingCall;
	std::vector<std::string> _calls;
	modules::HackRfLosses _losses;
	std::vector<std::chrono::system_clock::time_point> _sendTimes;
};

// Sends transfers much shorter than the real one's, so that tests are quick. The first byte of each is its number, all
// others are the frequency to which the device was tuned, in units of 100 MHz.
class FakeHackRfDevice final : public modules::IHackRfDevice
{
public:
	static constexpr int kTransferSamples = 1024;
	static constexpr auto kTransferPeriod = std::chrono::milliseconds(1);
	static constexpr auto kTuningTime = std::chrono::milliseconds(3);

	FakeHackRfDevice(HackRfDesk& desk, std::string serialNumber) : _desk(desk), _serialNumber(std::move(serialNumber))
	{
		++_desk.openCount;
	}

	~FakeHackRfDevice() override
	{
		Stop();
		--_desk.openCount;
	}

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
		if (const modules::HackRfResult result = Set("start", ""); !result)
			return result;
		_isStreaming = true;
		_desk.ClearSendTimes();
		_thread = std::jthread([this, &receiver](std::stop_token stop)
		{
			std::vector<std::byte> samples(kTransferSamples * 2);
			for (int number = 0; !stop.stop_requested(); ++number)
			{
				std::this_thread::sleep_for(kTransferPeriod);
				if (!_desk.IsPlugged(_serialNumber) || _desk.hasStalled)
				{
					_isStreaming = false;
					return;
				}
				std::ranges::fill(samples, _frequencyByte.load());
				samples[0] = static_cast<std::byte>(number);
				receiver.Receive(samples);
				_desk.AddSendTime();
			}
		});
		return {};
	}

	void Stop() override
	{
		if (!_thread.joinable())
			return;
		_desk.Call("stop");
		_thread.request_stop();
		_thread.join();
		_isStreaming = false;
	}

	bool IsStreaming() override { return _isStreaming; }

private:
	modules::HackRfResult Set(const std::string& name, const std::string& value)
	{
		if (_desk.Call(name, value) && _desk.IsPlugged(_serialNumber))
			return {};
		return std::unexpected(name + " failed");
	}

	HackRfDesk& _desk;
	const std::string _serialNumber;
	std::atomic<bool> _isStreaming = false;
	std::atomic<std::byte> _frequencyByte = std::byte(0);
	std::jthread _thread;
};

class FakeHackRfLibrary final : public modules::IHackRfLibrary
{
public:
	explicit FakeHackRfLibrary(HackRfDesk& desk) : _desk(desk) {}

	std::vector<modules::HackRfListing> ListDevices() override
	{
		std::vector<modules::HackRfListing> devices;
		for (const std::string& serialNumber : _desk.Plugged())
			devices.push_back({serialNumber, "HackRF One"});
		return devices;
	}

	std::expected<std::unique_ptr<modules::IHackRfDevice>, std::string> Open(const std::string& serialNumber) override
	{
		if (!_desk.Call("open", serialNumber) || !_desk.IsPlugged(serialNumber))
			return std::unexpected("open failed");
		// libhackrf can't open a device twice either
		if (_desk.openCount > 0)
			return std::unexpected("already open");
		return std::make_unique<FakeHackRfDevice>(_desk, serialNumber);
	}

private:
	HackRfDesk& _desk;
};

} // namespace test
