// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfControl.hpp"

#include "base/Thread.hpp"
#include "modules/sources/hackrf/HackRfSession.hpp"

#include <algorithm>

namespace modules
{

// How soon a device that has stopped by itself is noticed. Asking costs no USB transfer.
constexpr auto kCheckPeriod = std::chrono::milliseconds(100);

HackRfControl::HackRfControl(std::unique_ptr<IHackRfLibrary> library, std::chrono::milliseconds scanPeriod)
	: _library(std::move(library)), _scanPeriod(scanPeriod)
{
	Scan();
	_thread = std::jthread([this](std::stop_token stop) { Run(stop); });
}

HackRfControl::~HackRfControl() = default;

std::vector<HackRfListing> HackRfControl::Devices() const
{
	const std::scoped_lock lock(_devicesMutex);
	return _devices;
}

bool HackRfControl::IsPresent(std::string_view serialNumber) const
{
	const std::scoped_lock lock(_devicesMutex);
	return std::ranges::contains(_devices, serialNumber, &HackRfListing::serialNumber);
}

void HackRfControl::Scan()
{
	std::vector<HackRfListing> devices = _library->ListDevices();
	_nextScan = std::chrono::steady_clock::now() + _scanPeriod;
	const std::scoped_lock lock(_devicesMutex);
	_devices = std::move(devices);
}

void HackRfControl::Add(base::Ref<HackRfSession> session)
{
	{
		const std::scoped_lock lock(_wakeMutex);
		_newSessions.push_back(std::move(session));
	}
	Wake();
}

void HackRfControl::Wake()
{
	{
		const std::scoped_lock lock(_wakeMutex);
		_hasWork = true;
	}
	_wakeCondition.notify_one();
}

bool HackRfControl::IsInUse(const HackRfSession& asking) const
{
	return std::ranges::any_of(_sessions, [&asking](const base::Ref<HackRfSession>& session)
	{
		return session.Get() != &asking && session->HasOpenDevice() && session->SerialNumber() == asking.SerialNumber();
	});
}

void HackRfControl::Run(std::stop_token stop)
{
	base::SetUpCurrentThread("hackrf control", base::ThreadPriority::Normal);
	while (!stop.stop_requested())
	{
		TakeNewSessions();
		if (std::chrono::steady_clock::now() >= _nextScan)
			Scan();
		std::erase_if(_sessions, [](const base::Ref<HackRfSession>& session) { return !session->Work(); });

		std::unique_lock lock(_wakeMutex);
		_wakeCondition.wait_for(lock, stop, kCheckPeriod, [this] { return _hasWork; });
		_hasWork = false;
	}
}

void HackRfControl::TakeNewSessions()
{
	const std::scoped_lock lock(_wakeMutex);
	for (base::Ref<HackRfSession>& session : _newSessions)
		_sessions.push_back(std::move(session));
	_newSessions.clear();
}

} // namespace modules
