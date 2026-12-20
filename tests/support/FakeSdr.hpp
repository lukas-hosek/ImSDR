// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/sdr/ISdrLibrary.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// What the fake devices of every kind of SDR have in common
namespace test
{

// The hardware on the desk, for the tests: what is plugged in, what goes wrong, and what the app did with it.
// Shared by the test and the fake library, on any thread.
class SdrDesk
{
public:
	explicit SdrDesk(std::vector<std::string> plugged) : _plugged(std::move(plugged)) {}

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

private:
	mutable std::mutex _mutex;
	std::vector<std::string> _plugged;
	std::string _failingCall;
	std::vector<std::string> _calls;
	std::vector<std::chrono::system_clock::time_point> _sendTimes;
};

// Interface is that of one kind of device, which needs a constructor, the settings and Start(). Its destructor has to
// call Stop().
template <class Interface, class Desk>
class FakeSdrDevice : public Interface
{
public:
	static constexpr auto kTransferPeriod = std::chrono::milliseconds(1);
	static constexpr auto kTuningTime = std::chrono::milliseconds(3);

	~FakeSdrDevice() override { --_desk.openCount; }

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

protected:
	FakeSdrDevice(Desk& desk, std::string serialNumber) : _desk(desk), _serialNumber(std::move(serialNumber))
	{
		++_desk.openCount;
	}

	modules::SdrResult Set(const std::string& name, const std::string& value)
	{
		if (_desk.Call(name, value) && _desk.IsPlugged(_serialNumber))
			return {};
		return std::unexpected(name + " failed");
	}

	// send gets the number of the transfer, from 0
	modules::SdrResult StartSending(std::function<void(int)> send)
	{
		if (const modules::SdrResult result = Set("start", ""); !result)
			return result;
		_isStreaming = true;
		_desk.ClearSendTimes();
		_thread = std::jthread([this, send = std::move(send)](std::stop_token stop)
		{
			for (int number = 0; !stop.stop_requested(); ++number)
			{
				std::this_thread::sleep_for(kTransferPeriod);
				if (!_desk.IsPlugged(_serialNumber) || _desk.hasStalled)
				{
					_isStreaming = false;
					return;
				}
				send(number);
				_desk.AddSendTime();
			}
		});
		return {};
	}

	Desk& _desk;

private:
	const std::string _serialNumber;
	std::atomic<bool> _isStreaming = false;
	std::jthread _thread;
};

template <class Interface, class DeviceInterface, class Device, class Desk>
class FakeSdrLibrary : public Interface
{
public:
	FakeSdrLibrary(Desk& desk, std::string name) : _desk(desk), _name(std::move(name)) {}

	std::vector<modules::SdrListing> ListDevices() override
	{
		std::vector<modules::SdrListing> devices;
		for (const std::string& serialNumber : _desk.Plugged())
			devices.push_back({serialNumber, _name});
		return devices;
	}

	std::expected<std::unique_ptr<DeviceInterface>, std::string> Open(const std::string& serialNumber) override
	{
		if (!_desk.Call("open", serialNumber) || !_desk.IsPlugged(serialNumber))
			return std::unexpected("open failed");
		// The real libraries can't open a device twice either
		if (_desk.openCount > 0)
			return std::unexpected("already open");
		return std::make_unique<Device>(_desk, serialNumber);
	}

private:
	Desk& _desk;
	const std::string _name;
};

} // namespace test
