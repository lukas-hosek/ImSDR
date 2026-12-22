// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrSession.hpp"

#include "modules/sources/sdr/SdrCalls.hpp"
#include "modules/sources/sdr/SdrSession.inl"

#include <algorithm>
#include <cmath>

namespace modules
{

template class SdrSession<RtlSdrTypes>;

// Samples may be missing in the first 100,000 bytes of a run
constexpr int kRtlSdrFirstTransfers = 4;

void RtlSdrSession::OnDeviceOpened()
{
	_deviceState.reset();
	NextReport().tuner = std::string_view(Device().Tuner().name);
}

void RtlSdrSession::OnRunStarting()
{
	_transfersToSkip = kRtlSdrFirstTransfers;
	_lossMeter = RtlSdrLossMeter(SampleRate());
	_lossCount = 0;
	_longestLoss = 0;
}

RtlSdrSession::DeviceState RtlSdrSession::DescribeDevice(const Request& request)
{
	const RtlSdrSettings& settings = request.settings;
	return {
		// The device takes a correction of its own, but only in whole ppm
		.frequency = static_cast<uint32_t>(std::llround(CorrectForClock(request.tunerFrequency, settings.ppm))),
		.sampleRate = static_cast<uint32_t>(settings.sampleRate),
		.filter = RtlSdrFilterRequest(settings.filterWidth),
		.gain = settings.gain,
		.biasTee = settings.biasTee,
	};
}

SdrResult RtlSdrSession::ApplySettings(const Request& request)
{
	const DeviceState next = DescribeDevice(request);
	const DeviceState last = _deviceState.value_or(DeviceState());

	SdrCalls calls(!_deviceState);
	IRtlSdrDevice& device = Device();
	// First, as the rate and the filter tune again, and there is no frequency to tune to in a device just opened
	calls.MakeIf(next.frequency != last.frequency, [&] { return device.SetFrequency(next.frequency); });
	calls.MakeIf(next.sampleRate != last.sampleRate, [&] { return device.SetSampleRate(next.sampleRate); });
	calls.MakeIf(next.filter != last.filter, [&] { return device.SetFilter(next.filter); });
	calls.MakeIf(next.gain != last.gain, [&] { return device.SetGain(next.gain); });
	calls.MakeIf(next.biasTee != last.biasTee, [&] { return device.SetBiasTee(next.biasTee); });
	if (calls.Result())
		_deviceState = next;
	return calls.Result();
}

void RtlSdrSession::OnRunEnded()
{
	// The device would leave the voltage on the antenna port, also after ImSDR has quit. So it is switched off however
	// the run has ended, and whatever ImSDR knows about it.
	static_cast<void>(Device().SetBiasTee(false));
	if (_deviceState)
		_deviceState->biasTee = false;
}

void RtlSdrSession::Receive(std::span<const uint8_t> samples, std::chrono::steady_clock::time_point arrival)
{
	if (_transfersToSkip > 0)
	{
		--_transfersToSkip;
		return;
	}
	samples = samples.first(std::min(samples.size() / 2, size_t{kRtlSdrTransferSamples}) * 2);
	const int sampleCount = static_cast<int>(samples.size() / 2);
	if (const uint64_t lostCount = _lossMeter.Add(arrival, sampleCount); lostCount > 0)
	{
		SkipSamples(lostCount);
		_lossCount.fetch_add(1, std::memory_order_relaxed);
		_longestLoss = std::max(_longestLoss.load(), static_cast<double>(lostCount) / SampleRate());
	}
	Deliver(dsp::SampleFormat::Cu8, sampleCount, [samples](std::span<std::byte> block)
	{
		std::ranges::copy(std::as_bytes(samples), block.begin());
	});
}

} // namespace modules
