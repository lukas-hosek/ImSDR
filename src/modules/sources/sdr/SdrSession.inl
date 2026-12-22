// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// The rest of SdrSession, only for the one .cpp file per kind of device that instantiates it
#include "modules/sources/sdr/SdrSession.hpp"

#include <format>

namespace modules
{

constexpr auto kSdrPollPeriod = std::chrono::seconds(1);

template <class Types>
void SdrSession<Types>::Send(const Request& request)
{
	_requestToControl.Write(request);
	_control.Wake();
}

template <class Types>
bool SdrSession<Types>::Work()
{
	_requestToControl.Fetch();
	const Request& request = _requestToControl.Get();
	_runId = request.runId;

	if (_runId != _report.endedRunId)
	{
		if (!request.isRunWanted)
			EndRun(request.end, "");
		else if (!_isStreaming)
			StartRun(request);
		else if (const SdrResult result = Apply(request); !result)
			EndRun(dsp::RunEnd::Stopped, result.error());
		else
			CheckRun();
	}
	// Between two runs of a restart it stays open, because opening it takes a while
	if (_runId == _report.endedRunId && request.end == dsp::RunEnd::Stopped)
		_device = nullptr;

	if (request.isClosing && _runId == _report.endedRunId)
	{
		_device = nullptr;
		_isReleased = true;
		_isReleased.notify_all();
		return false;
	}
	if constexpr (Types::kHasFirmware)
	{
		if (!_device)
			ReadFirmware();
	}
	return true;
}

template <class Types>
void SdrSession<Types>::StartRun(const Request& request)
{
	// The source that was active before this one is about to close it
	if (_control.IsInUse(*this))
		return;

	_report.error = {};
	_sampleRate = request.settings.sampleRate;
	_receivedSamples = 0;
	_lastTuning.reset();
	_appliedTuning.reset();
	OnRunStarting();
	const SdrResult result = Open()
		.and_then([this, &request] { return Apply(request); })
		.and_then([this] { return StartDevice(); });
	if (!result)
	{
		EndRun(dsp::RunEnd::Stopped, result.error());
		return;
	}
	_isStreaming = true;
	OnRunStarted();
	_nextPoll = std::chrono::steady_clock::now() + kSdrPollPeriod;
	_report.startedRunId = request.runId;
	SendReport();
}

template <class Types>
SdrResult SdrSession<Types>::Open()
{
	if (_device)
		return {};
	std::expected<std::unique_ptr<typename Types::Device>, std::string> device = _control.Library().Open(_serialNumber);
	if (!device)
		return std::unexpected(device.error());
	_device = std::move(*device);
	if constexpr (Types::kHasFirmware)
	{
		if (_report.firmware.IsEmpty())
			_report.firmware = std::string_view(_device->ReadFirmwareVersion().value_or(""));
	}
	OnDeviceOpened();
	return {};
}

template <class Types>
SdrResult SdrSession<Types>::Apply(const Request& request)
{
	if (const SdrResult result = ApplySettings(request); !result)
		return result;
	// After the device is tuned, so that no block gets the new frequency too early
	const Tuning tuning = {request.tunerFrequency, request.converter, {}};
	if (!_appliedTuning || !tuning.HasSameFrequency(*_appliedTuning))
		_tuning.Write(tuning);
	_appliedTuning = tuning;
	return {};
}

template <class Types>
void SdrSession<Types>::CheckRun()
{
	if (!_device->IsStreaming())
	{
		_control.Scan();
		EndRun(dsp::RunEnd::Stopped, _control.IsPresent(_serialNumber) ?
			std::format("The {} has stopped sending samples", Types::kShortName) :
			std::format("The {} was unplugged", Types::kShortName));
		return;
	}
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	if (now < _nextPoll)
		return;
	_nextPoll = now + kSdrPollPeriod;
	Poll();
	SendReport();
}

template <class Types>
void SdrSession<Types>::EndRun(dsp::RunEnd end, const std::string& error)
{
	if (_isStreaming)
		_device->Stop();
	_isStreaming = false;
	if (_device)
	{
		// However the run has ended, and whatever ImSDR knows about the device
		if constexpr (Types::kKeepsBiasTee)
			static_cast<void>(_device->SetBiasTee(false));
		OnRunEnded();
	}
	if (!error.empty())
		_device = nullptr;
	_report.endedRunId = _runId;
	_report.end = end;
	_report.error = std::string_view(error);
	SendReport();
	// Last: then the main thread may begin the next run
	_pipeline.EndRun(end);
}

template <class Types>
void SdrSession<Types>::ReadFirmware()
{
	const bool isPresent = _control.IsPresent(_serialNumber);
	if (isPresent == _hasAskedForFirmware || (isPresent && _control.IsInUse(*this)))
		return;
	// Once each time it is plugged in: its firmware may have been updated, or another program may be using it
	_hasAskedForFirmware = isPresent;
	if (!isPresent)
		return;
	_report.firmware = {};
	if (Open())
		SendReport();
	// Other programs can use it while ImSDR doesn't
	_device = nullptr;
}

} // namespace modules
