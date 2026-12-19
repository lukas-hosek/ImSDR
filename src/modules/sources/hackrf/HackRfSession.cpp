// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfSession.hpp"

#include "base/Thread.hpp"

#include <algorithm>
#include <cmath>
#include <thread>

namespace modules
{

constexpr size_t kBytesPerSample = 2;
constexpr auto kPollPeriod = std::chrono::seconds(1);
// For the first samples. At 2 MS/s they take 65 ms.
constexpr auto kLongestBeginning = std::chrono::milliseconds(500);

HackRfSession::HackRfSession(HackRfControl& control, SourcePipeline& pipeline, std::string serialNumber)
	: _control(control), _pipeline(pipeline), _serialNumber(std::move(serialNumber))
{
}

void HackRfSession::Send(const HackRfRequest& request)
{
	_requestToControl.Write(request);
	_control.Wake();
}

bool HackRfSession::Work()
{
	_requestToControl.Fetch();
	const HackRfRequest& request = _requestToControl.Get();
	_runId = request.runId;

	if (_runId != _report.endedRunId)
	{
		if (!request.isRunWanted)
			EndRun(request.end, "");
		else if (!_isStreaming)
			StartRun(request);
		else if (const HackRfResult result = Apply(request); !result)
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
	if (!_device)
		ReadFirmware();
	return true;
}

void HackRfSession::StartRun(const HackRfRequest& request)
{
	// The source that was active before this one is about to close it
	if (_control.IsInUse(*this))
		return;

	_report.error = {};
	_report.losses = {};
	_sampleRate = request.settings.sampleRate;
	_receivedSamples = 0;
	_lastTuning.reset();
	_isReadjusted = false;
	_hasNewLosses = false;
	_isSkipping = true;
	_hasReceived = false;
	_deviceState.reset();
	const HackRfResult result = Open()
		.and_then([this, &request] { return Apply(request); })
		.and_then([this] { return _device->Start(*this); });
	if (!result)
	{
		EndRun(dsp::RunEnd::Stopped, result.error());
		return;
	}
	_isStreaming = true;
	SkipBeginning();
	_nextPoll = std::chrono::steady_clock::now() + kPollPeriod;
	_report.startedRunId = request.runId;
	SendReport();
}

HackRfResult HackRfSession::Open()
{
	if (_device)
		return {};
	std::expected<std::unique_ptr<IHackRfDevice>, std::string> device = _control.Library().Open(_serialNumber);
	if (!device)
		return std::unexpected(device.error());
	_device = std::move(*device);
	_isThreadSetUp = false; // every open device has its own
	if (_report.firmware.IsEmpty())
		_report.firmware = std::string_view(_device->ReadFirmwareVersion().value_or(""));
	_report.hasExternalClock = _device->HasExternalClock().value_or(false);
	return {};
}

HackRfSession::DeviceState HackRfSession::DescribeDevice(const HackRfRequest& request)
{
	const HackRfSettings& settings = request.settings;
	// A clock that runs too fast multiplies every frequency, so it gets a lower one
	const double clockError = 1 + settings.ppm * 1e-6;
	return {
		.sampleRate = settings.sampleRate / clockError,
		.filterWidth = static_cast<uint32_t>(HackRfFilterWidth(settings)),
		.frequency = static_cast<uint64_t>(std::llround(std::max(0.0, request.tunerFrequency / clockError))),
		.lnaGain = settings.lnaGain,
		.vgaGain = settings.vgaGain,
		.preamp = settings.preamp,
		.biasTee = settings.biasTee,
		.tuning = {request.tunerFrequency, request.converter},
	};
}

HackRfResult HackRfSession::Apply(const HackRfRequest& request)
{
	const DeviceState next = DescribeDevice(request);
	const DeviceState last = _deviceState.value_or(DeviceState());
	const bool isFirst = !_deviceState;

	// Only what has changed, because some of it disturbs the samples
	HackRfResult result;
	const auto set = [&result, isFirst](bool hasChanged, const auto& call)
	{
		if (result && (isFirst || hasChanged))
			result = call();
	};
	const bool hasNewRate = next.sampleRate != last.sampleRate;
	set(hasNewRate, [&] { return _device->SetSampleRate(next.sampleRate); });
	set(hasNewRate || next.filterWidth != last.filterWidth, [&] { return _device->SetFilterWidth(next.filterWidth); });
	set(next.frequency != last.frequency, [&] { return _device->SetFrequency(next.frequency); });
	set(next.lnaGain != last.lnaGain, [&] { return _device->SetLnaGain(next.lnaGain); });
	set(next.vgaGain != last.vgaGain, [&] { return _device->SetVgaGain(next.vgaGain); });
	set(next.preamp != last.preamp, [&] { return _device->SetPreamp(next.preamp); });
	set(next.biasTee != last.biasTee, [&] { return _device->SetBiasTee(next.biasTee); });
	if (!result)
		return result;
	// After the device is tuned, so that no block gets the new frequency too early
	if (isFirst || next.tuning != last.tuning)
		_tuning.Write(next.tuning);
	if (!isFirst && !next.HasSameAdjustment(last))
		_isReadjusted = true;
	_deviceState = next;
	return {};
}

void HackRfSession::SkipBeginning()
{
	// The device begins before the first transfer is ready to take its samples, so there is always a gap in that one.
	// Nobody should see a warning for it, or record it.
	const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now() + kLongestBeginning;
	while (!_hasReceived && _device->IsStreaming() && std::chrono::steady_clock::now() < end)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	_ignoredGaps = _device->ReadLosses().value_or(HackRfLosses()).gapCount;
	_isSkipping = false;
}

std::expected<HackRfLosses, std::string> HackRfSession::ReadLosses()
{
	return _device->ReadLosses().transform([this](HackRfLosses losses)
	{
		losses.gapCount -= std::min(_ignoredGaps, losses.gapCount);
		return losses;
	});
}

void HackRfSession::CheckRun()
{
	if (!_device->IsStreaming())
	{
		_control.Scan();
		EndRun(dsp::RunEnd::Stopped, _control.IsPresent(_serialNumber) ? "The HackRF has stopped sending samples" :
			"The HackRF was unplugged");
		return;
	}
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	if (now < _nextPoll)
		return;
	_nextPoll = now + kPollPeriod;
	// Errors don't matter here: if the device is gone, the next check notices it
	if (const std::expected<HackRfLosses, std::string> losses = ReadLosses())
	{
		if (losses->gapCount != _report.losses.gapCount)
			_hasNewLosses = true;
		_report.losses = *losses;
	}
	_report.hasExternalClock = _device->HasExternalClock().value_or(_report.hasExternalClock);
	SendReport();
}

void HackRfSession::EndRun(dsp::RunEnd end, const std::string& error)
{
	if (_isStreaming)
		_device->Stop();
	_isStreaming = false;
	if (!error.empty())
		_device = nullptr;
	_report.endedRunId = _runId;
	_report.end = end;
	_report.error = std::string_view(error);
	SendReport();
	// Last: then the main thread may begin the next run
	_pipeline.EndRun(end);
}

void HackRfSession::ReadFirmware()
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

void HackRfSession::Receive(std::span<const std::byte> samples)
{
	if (!_isThreadSetUp)
		base::SetUpCurrentThread("hackrf usb", base::ThreadPriority::Realtime);
	_isThreadSetUp = true;
	_hasReceived = true;
	if (_isSkipping)
		return;

	const int sampleCount = std::min(static_cast<int>(samples.size() / kBytesPerSample), kHackRfTransferSamples);
	const std::chrono::duration<double> duration(sampleCount / _sampleRate);
	_tuning.Fetch();
	const Tuning& tuning = _tuning.Get();
	if (const base::Ref<dsp::Block> block = _pipeline.TryAcquire())
	{
		block->Prepare({
			.firstSample = _receivedSamples,
			.centerFrequency = tuning.converter.ToRf(tuning.tunerFrequency),
			.time = std::chrono::system_clock::now() -
				std::chrono::duration_cast<std::chrono::system_clock::duration>(duration),
			.retuned = _lastTuning && !tuning.HasSameSignal(*_lastTuning),
			.readjusted = _isReadjusted.exchange(false),
			.samplesLost = _hasNewLosses.exchange(false),
			.mirrored = tuning.converter.IsMirroring(),
			.converter = tuning.converter,
		}, dsp::SampleFormat::Ci8, sampleCount);
		std::ranges::copy(samples.first(static_cast<size_t>(sampleCount) * kBytesPerSample),
			block->WritableBytes().begin());
		_pipeline.Publish(block);
		_lastTuning = tuning;
	}
	_receivedSamples += static_cast<uint64_t>(sampleCount);
}

} // namespace modules
