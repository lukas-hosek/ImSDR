// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/RefCounted.hpp"
#include "modules/sources/hackrf/IHackRfLibrary.hpp"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace modules
{

class HackRfSession;

// The one thread that calls libhackrf: its calls block, and some would disturb each other. It looks for devices and
// works for the sessions, of which every source has one. On the main thread unless noted otherwise.
class HackRfControl final
{
public:
	static constexpr std::chrono::milliseconds kScanPeriod{1000};

	// Looks for devices once before it returns, so that the list is complete from the start
	explicit HackRfControl(std::unique_ptr<IHackRfLibrary> library, std::chrono::milliseconds scanPeriod = kScanPeriod);
	~HackRfControl();

	// Any thread: those that are plugged in
	std::vector<HackRfListing> Devices() const;
	bool IsPresent(std::string_view serialNumber) const;

	void Add(base::Ref<HackRfSession> session);
	void Wake(); // a session has something to do

	// Control thread, for the sessions
	IHackRfLibrary& Library() { return *_library; }
	void Scan();
	// Whether another session still has this device open
	bool IsInUse(const HackRfSession& asking) const;

private:
	void Run(std::stop_token stop);
	void TakeNewSessions();

	const std::unique_ptr<IHackRfLibrary> _library;
	const std::chrono::milliseconds _scanPeriod;

	mutable std::mutex _devicesMutex;
	std::vector<HackRfListing> _devices;

	// Never held during a call to the library, so the main thread doesn't wait for one
	std::mutex _wakeMutex;
	std::condition_variable_any _wakeCondition;
	bool _hasWork = false;
	std::vector<base::Ref<HackRfSession>> _newSessions;

	// Control thread only
	std::vector<base::Ref<HackRfSession>> _sessions;
	std::chrono::steady_clock::time_point _nextScan;

	std::jthread _thread; // last, so that it ends before anything it uses
};

} // namespace modules
