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
	const RtlSdrTuner& tuner = Device().Tuner();
	NextReport().tuner = std::string_view(tuner.name);
	NextReport().hasUpconverter = tuner.hasUpconverter;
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
		.isDirectSampling = request.tunerFrequency < kRtlSdrLowestTunerFrequency && !Device().Tuner().hasUpconverter,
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
	// The other calls tune again, so the frequency comes first. But the tuner never gets one that it doesn't have.
	const bool isLeavingTuner = next.isDirectSampling && !last.isDirectSampling;
	const bool isReturningToTuner = last.isDirectSampling && !next.isDirectSampling;
	if (isLeavingTuner)
		calls.Make([&] { return device.SetDirectSampling(true); });
	TuningTime& tuningTime = next.isDirectSampling || last.isDirectSampling ? _directSamplingTime : _tunerTime;
	calls.MakeIf(next.frequency != last.frequency, [&] { return Tune(request, next.frequency, tuningTime); });
	if (isReturningToTuner)
		calls.Make([&] { return device.SetDirectSampling(false); });
	calls.MakeIf(next.sampleRate != last.sampleRate, [&] { return device.SetSampleRate(next.sampleRate); });
	if (!next.isDirectSampling)
	{
		calls.MakeIf(isReturningToTuner || next.filter != last.filter, [&] { return device.SetFilter(next.filter); });
		calls.MakeIf(isReturningToTuner || next.gain != last.gain, [&] { return device.SetGain(next.gain); });
	}
	calls.MakeIf(next.biasTee != last.biasTee, [&] { return device.SetBiasTee(next.biasTee); });
	if (calls.Result())
		_deviceState = next;
	return calls.Result();
}

SdrResult RtlSdrSession::Tune(const Request& request, uint32_t frequency, TuningTime& time)
{
	// Or it would count as a part of the call after a pause, and not otherwise
	Device().WakeUp();
	const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
	ExpectTuning(request,
		begin + std::chrono::duration_cast<std::chrono::steady_clock::duration>(time.shareUntilTuned * time.length));
	const SdrResult result = Device().SetFrequency(frequency);
	time.length = std::chrono::steady_clock::now() - begin;
	return result;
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
