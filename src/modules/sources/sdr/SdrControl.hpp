// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/RefCounted.hpp"
#include "modules/sources/sdr/ISdrLibrary.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace modules
{

// The half of a source that works with its device, as the control thread sees it
class ISdrSession : public base::RefCounted
{
public:
	virtual const std::string& SerialNumber() const = 0;
	virtual bool HasOpenDevice() const = 0;
	// To be called often. False once it is finished for good.
	virtual bool Work() = 0;
};

// The one thread that calls the library of one kind of SDR: its calls block, and some would disturb each other. It
// looks for devices and works for the sessions, of which every source has one. On the main thread unless noted
// otherwise. Each kind derives its own, which knows the library's type.
class SdrControl
{
public:
	static constexpr std::chrono::milliseconds kScanPeriod{1000};

	// Any thread: those that are plugged in
	std::vector<SdrListing> Devices() const;
	bool IsPresent(std::string_view serialNumber) const;
	uint32_t ChangeCount() const { return _changeCount; } // how often that list has changed

	void Add(base::Ref<ISdrSession> session);
	void Wake(); // a session has something to do

	// Control thread, for the sessions
	void Scan();
	// Whether another session still has this device open
	bool IsInUse(const ISdrSession& asking) const;

protected:
	// Looks for devices once before it returns, so that the list is complete from the start
	SdrControl(std::string threadName, std::unique_ptr<ISdrLibrary> library, std::chrono::milliseconds scanPeriod);
	~SdrControl();

	ISdrLibrary& Library() { return *_library; } // control thread

private:
	void Run(std::stop_token stop);
	void TakeNewSessions();

	const std::string _threadName;
	const std::unique_ptr<ISdrLibrary> _library;
	const std::chrono::milliseconds _scanPeriod;

	mutable std::mutex _devicesMutex;
	std::vector<SdrListing> _devices;
	std::atomic<uint32_t> _changeCount = 0;

	// Never held during a call to the library, so the main thread doesn't wait for one
	std::mutex _wakeMutex;
	std::condition_variable_any _wakeCondition;
	bool _hasWork = false;
	std::vector<base::Ref<ISdrSession>> _newSessions;

	// Control thread only
	std::vector<base::Ref<ISdrSession>> _sessions;
	std::chrono::steady_clock::time_point _nextScan;

	std::jthread _thread; // last, so that it ends before anything it uses
};

} // namespace modules
