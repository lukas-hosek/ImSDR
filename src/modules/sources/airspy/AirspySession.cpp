// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/airspy/AirspySession.hpp"

#include "base/Thread.hpp"
#include "dsp/SampleConversion.hpp"
#include "modules/sources/sdr/SdrCalls.hpp"
#include "modules/sources/sdr/SdrSession.inl"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace modules
{

template class SdrSession<AirspyTypes>;

void AirspySession::OnRunStarting()
{
	_deviceState.reset();
	_adcLevel.Clear();
	_converter.Reset();
	_isSuppressingSpurs = false;
	_isFirstTransfer = true;
}

AirspySession::DeviceState AirspySession::DescribeDevice(const Request& request)
{
	const AirspySettings& settings = request.settings;
	const bool isManual = settings.gainMode == AirspyGainMode::Manual;
	// The kept centre is a part of the sample rate, so the clock's error is in it already
	const double frequency = CorrectForClock(request.tunerFrequency, settings.ppm) - AirspyKeptCenter(settings);
	return {
		// The device has no rates in between, so only the frequency is corrected for its clock
		.sampleRate = static_cast<uint32_t>(settings.sampleRate),
		.frequency = static_cast<uint32_t>(std::llround(std::max(0.0, frequency))),
		.gains = AirspyGainsOf(settings),
		.isLnaAutomatic = isManual && settings.isLnaAutomatic,
		.isMixerAutomatic = isManual && settings.isMixerAutomatic,
		.biasTee = settings.biasTee,
		.filterStep = AirspyFilterStep(AirspyFilterWidth(settings)),
	};
}

SdrResult AirspySession::ApplySettings(const Request& request)
{
	const std::string_view firmware = NextReport().firmware.View();
	if (const double sampleRate = request.settings.sampleRate; !AirspyFirmwareHasRate(firmware, sampleRate))
	{
		return std::unexpected(std::format("{:g} MS/s needs firmware {} or newer, but this Airspy has {}",
			sampleRate / 1e6, kAirspyFirmwareWithAllRates, firmware));
	}
	_shouldSuppressSpurs = request.settings.suppressesSpurs && CanSuppressAirspySpurs(request.settings.sampleRate);

	const DeviceState next = DescribeDevice(request);
	const DeviceState last = _deviceState.value_or(DeviceState());
	const bool isFirst = !_deviceState;

	SdrCalls calls(isFirst);
	IAirspyDevice& device = Device();
	calls.MakeIf(next.sampleRate != last.sampleRate, [&] { return device.SetSampleRate(next.sampleRate); });
	calls.MakeIf(next.frequency != last.frequency, [&] { return device.SetFrequency(next.frequency); });

	// A gain that is set counts only once the tuner no longer chooses it, and has to be set again then
	const bool hasNewLnaMode = next.isLnaAutomatic != last.isLnaAutomatic;
	const bool hasNewMixerMode = next.isMixerAutomatic != last.isMixerAutomatic;
	calls.MakeIf(hasNewLnaMode, [&] { return device.SetLnaAutomatic(next.isLnaAutomatic); });
	calls.MakeIf(hasNewMixerMode, [&] { return device.SetMixerAutomatic(next.isMixerAutomatic); });
	if (!next.isLnaAutomatic)
		calls.MakeIf(hasNewLnaMode || next.gains.lna != last.gains.lna,
			[&] { return device.SetLnaGain(next.gains.lna); });
	if (!next.isMixerAutomatic)
		calls.MakeIf(hasNewMixerMode || next.gains.mixer != last.gains.mixer,
			[&] { return device.SetMixerGain(next.gains.mixer); });
	calls.MakeIf(next.gains.vga != last.gains.vga, [&] { return device.SetVgaGain(next.gains.vga); });

	calls.MakeIf(next.biasTee != last.biasTee, [&] { return device.SetBiasTee(next.biasTee); });
	if (!isFirst) // it can only be set after the start
		calls.MakeIf(next.filterStep != last.filterStep, [&] { return device.SetFilter(next.filterStep); });
	if (calls.Result())
		_deviceState = next;
	return calls.Result();
}

SdrResult AirspySession::StartDevice()
{
	IAirspyDevice& device = Device();
	if (const SdrResult result = device.Start(*this); !result)
		return result;
	const SdrResult result = device.SetFilter(_deviceState->filterStep);
	if (!result)
		device.Stop();
	return result;
}

void AirspySession::Receive(std::span<const int16_t> samples, uint64_t lostSamples)
{
	TakeTransfer(samples.size(), lostSamples, [samples](size_t start, std::span<int16_t> piece)
	{
		std::ranges::copy(samples.subspan(start, piece.size()), piece.begin());
		return dsp::MeasureLevel(piece);
	});
}

void AirspySession::ReceivePacked(std::span<const std::byte> bytes, uint64_t lostSamples)
{
	TakeTransfer(bytes.size() / 3 * 2, lostSamples, [bytes](size_t start, std::span<int16_t> piece)
	{
		return dsp::UnpackRealSamples(bytes.subspan(start / 2 * 3, piece.size() / 2 * 3), piece);
	});
}

template <class Fill>
void AirspySession::TakeTransfer(size_t sampleCount, uint64_t lostSamples, const Fill& fill)
{
	if (_isFirstTransfer)
	{
		// Every run has a thread of its own
		base::SetUpCurrentThread("airspy usb", base::ThreadPriority::Realtime);
		// The tuner needs up to 5 ms before there is a signal, and with USB packing, garbage may come before that.
		// Nobody should hear, see or record it.
		_isFirstTransfer = false;
		return;
	}

	const bool wasSuppressingSpurs = std::exchange(_isSuppressingSpurs, _shouldSuppressSpurs.load());
	if (_isSuppressingSpurs && !wasSuppressingSpurs)
		_spurs.Reset(SampleRate());
	if (lostSamples > 0)
	{
		SkipSamples(lostSamples / 2);
		_converter.Reset(); // so that no result mixes the signals from before and after
		_spurs.Skip(lostSamples / 2);
	}
	constexpr size_t kInputStep = dsp::RealToIqConverter12Bit::kInputStep;
	sampleCount = std::min(sampleCount / kInputStep * kInputStep, size_t{2} * kAirspyTransferSamples);
	dsp::SignalLevel level;
	// In pieces, so that the samples stay in the L1 cache between the steps
	const auto forEachPiece = [&](const auto& process)
	{
		for (size_t start = 0; start < sampleCount; start += _piece.Size())
		{
			const std::span<int16_t> piece = _piece.Span().first(std::min(_piece.Size(), sampleCount - start));
			const dsp::SignalLevel pieceLevel = fill(start, piece);
			level.power += pieceLevel.power * static_cast<float>(piece.size()) / static_cast<float>(sampleCount);
			level.peak = std::max(level.peak, pieceLevel.peak);
			process(start, piece);
		}
	};
	const bool isDelivered = Deliver(dsp::SampleFormat::Ci16, static_cast<int>(sampleCount / 2),
		[&](std::span<std::byte> block)
		{
			int16_t* const components = reinterpret_cast<int16_t*>(block.data());
			forEachPiece([&](size_t start, std::span<const int16_t> piece)
			{
				_converter.Process(piece, components + start);
				if (_isSuppressingSpurs)
					_spurs.Process({components + start, piece.size()});
			});
		});
	if (!isDelivered)
	{
		forEachPiece([&](size_t, std::span<const int16_t> piece) { _converter.Skip(piece); });
		_spurs.Skip(sampleCount / 2);
	}
	_adcLevel.Report(level);
}

} // namespace modules
