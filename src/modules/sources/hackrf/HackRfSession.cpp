// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfSession.hpp"

#include "base/Thread.hpp"
#include "modules/sources/sdr/SdrSession.inl"

#include <algorithm>
#include <cmath>
#include <thread>

namespace modules
{

template class SdrSession<HackRfTypes>;

constexpr size_t kBytesPerSample = 2;
// For the first samples. At 2 MS/s they take 65 ms.
constexpr auto kLongestBeginning = std::chrono::milliseconds(500);

void HackRfSession::OnDeviceOpened()
{
	_isThreadSetUp = false; // every open device has its own
	NextReport().hasExternalClock = Device().HasExternalClock().value_or(false);
}

void HackRfSession::OnRunStarting()
{
	NextReport().losses = {};
	_isReadjusted = false;
	_hasNewLosses = false;
	_isSkipping = true;
	_hasReceived = false;
	_deviceState.reset();
}

HackRfSession::DeviceState HackRfSession::DescribeDevice(const Request& request)
{
	const HackRfSettings& settings = request.settings;
	const double frequency = CorrectForClock(request.tunerFrequency, settings.ppm);
	return {
		.sampleRate = CorrectForClock(settings.sampleRate, settings.ppm),
		.filterWidth = static_cast<uint32_t>(HackRfFilterWidth(settings)),
		.frequency = static_cast<uint64_t>(std::llround(std::max(0.0, frequency))),
		.lnaGain = settings.lnaGain,
		.vgaGain = settings.vgaGain,
		.preamp = settings.preamp,
		.biasTee = settings.biasTee,
	};
}

SdrResult HackRfSession::ApplySettings(const Request& request)
{
	const DeviceState next = DescribeDevice(request);
	const DeviceState last = _deviceState.value_or(DeviceState());
	const bool isFirst = !_deviceState;

	SdrResult result;
	const auto set = [&result, isFirst](bool hasChanged, const auto& call)
	{
		if (result && (isFirst || hasChanged))
			result = call();
	};
	IHackRfDevice& device = Device();
	const bool hasNewRate = next.sampleRate != last.sampleRate;
	set(hasNewRate, [&] { return device.SetSampleRate(next.sampleRate); });
	set(hasNewRate || next.filterWidth != last.filterWidth, [&] { return device.SetFilterWidth(next.filterWidth); });
	set(next.frequency != last.frequency, [&] { return device.SetFrequency(next.frequency); });
	set(next.lnaGain != last.lnaGain, [&] { return device.SetLnaGain(next.lnaGain); });
	set(next.vgaGain != last.vgaGain, [&] { return device.SetVgaGain(next.vgaGain); });
	set(next.preamp != last.preamp, [&] { return device.SetPreamp(next.preamp); });
	set(next.biasTee != last.biasTee, [&] { return device.SetBiasTee(next.biasTee); });
	if (!result)
		return result;
	if (!isFirst && !next.HasSameAdjustment(last))
		_isReadjusted = true;
	_deviceState = next;
	return {};
}

void HackRfSession::OnRunStarted()
{
	// The device begins before the first transfer is ready to take its samples, so there is always a gap in that one.
	// Nobody should see a warning for it, or record it.
	const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now() + kLongestBeginning;
	while (!_hasReceived && Device().IsStreaming() && std::chrono::steady_clock::now() < end)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	_ignoredGaps = Device().ReadLosses().value_or(HackRfLosses()).gapCount;
	_isSkipping = false;
}

std::expected<HackRfLosses, std::string> HackRfSession::ReadLosses()
{
	return Device().ReadLosses().transform([this](HackRfLosses losses)
	{
		losses.gapCount -= std::min(_ignoredGaps, losses.gapCount);
		return losses;
	});
}

void HackRfSession::Poll()
{
	HackRfReport& report = NextReport();
	// Errors don't matter here: if the device is gone, the next check notices it
	if (const std::expected<HackRfLosses, std::string> losses = ReadLosses())
	{
		if (losses->gapCount != report.losses.gapCount)
			_hasNewLosses = true;
		report.losses = *losses;
	}
	report.hasExternalClock = Device().HasExternalClock().value_or(report.hasExternalClock);
}

void HackRfSession::MarkBlock(dsp::BlockInfo& info)
{
	info.readjusted = _isReadjusted.exchange(false);
	info.samplesLost = _hasNewLosses.exchange(false);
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
	Deliver(dsp::SampleFormat::Ci8, sampleCount, [&samples](std::span<std::byte> block)
	{
		std::ranges::copy(samples.first(block.size()), block.begin());
	});
}

} // namespace modules
