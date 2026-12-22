// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/sdr/SdrControl.hpp"

#include "base/Thread.hpp"

#include <algorithm>

namespace modules
{

// How soon a device that has stopped by itself is noticed. Asking costs no USB transfer.
constexpr auto kCheckPeriod = std::chrono::milliseconds(100);

SdrControl::SdrControl(
	std::string threadName, std::unique_ptr<ISdrLibrary> library, std::chrono::milliseconds scanPeriod)
	: _threadName(std::move(threadName)), _library(std::move(library)), _scanPeriod(scanPeriod)
{
	Scan();
	_thread = std::jthread([this](std::stop_token stop) { Run(stop); });
}

SdrControl::~SdrControl() = default;

std::vector<SdrListing> SdrControl::Devices() const
{
	const std::scoped_lock lock(_devicesMutex);
	return _devices;
}

bool SdrControl::IsPresent(std::string_view serialNumber) const
{
	const std::scoped_lock lock(_devicesMutex);
	return std::ranges::contains(_devices, serialNumber, &SdrListing::serialNumber);
}

void SdrControl::Scan()
{
	std::vector<SdrListing> devices = _library->ListDevices();
	_nextScan = std::chrono::steady_clock::now() + _scanPeriod;
	const std::scoped_lock lock(_devicesMutex);
	if (devices == _devices)
		return;
	_devices = std::move(devices);
	++_changeCount;
}

void SdrControl::Add(base::Ref<ISdrSession> session)
{
	{
		const std::scoped_lock lock(_wakeMutex);
		_newSessions.push_back(std::move(session));
	}
	Wake();
}

void SdrControl::Wake()
{
	{
		const std::scoped_lock lock(_wakeMutex);
		_hasWork = true;
	}
	_wakeCondition.notify_one();
}

bool SdrControl::IsInUse(const ISdrSession& asking) const
{
	return std::ranges::any_of(_sessions, [&asking](const base::Ref<ISdrSession>& session)
	{
		return session.Get() != &asking && session->HasOpenDevice() && session->SerialNumber() == asking.SerialNumber();
	});
}

void SdrControl::Run(std::stop_token stop)
{
	base::SetUpCurrentThread(_threadName, base::ThreadPriority::Normal);
	while (!stop.stop_requested())
	{
		TakeNewSessions();
		if (std::chrono::steady_clock::now() >= _nextScan)
			Scan();
		std::erase_if(_sessions, [](const base::Ref<ISdrSession>& session) { return !session->Work(); });

		std::unique_lock lock(_wakeMutex);
		_wakeCondition.wait_for(lock, stop, kCheckPeriod, [this] { return _hasWork; });
		_hasWork = false;
	}
}

void SdrControl::TakeNewSessions()
{
	const std::scoped_lock lock(_wakeMutex);
	for (base::Ref<ISdrSession>& session : _newSessions)
		_sessions.push_back(std::move(session));
	_newSessions.clear();
}

} // namespace modules
