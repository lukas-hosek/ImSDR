// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/sdr/ISdrLibrary.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>

namespace modules
{

// Takes the samples, on a thread that belongs to the device. Must return within a few milliseconds, and not call the
// device.
class IRtlSdrReceiver
{
public:
	virtual ~IRtlSdrReceiver() = default;

	// I and Q in turn. The time is when they arrived.
	virtual void Receive(std::span<const uint8_t> samples, std::chrono::steady_clock::time_point arrival) = 0;
};

struct RtlSdrTuner
{
	std::string name; // "R820T"
	bool hasUpconverter = false; // it receives HF too, as the device moves that up in front of it
};

// An open RTL-SDR, until it is destroyed
class IRtlSdrDevice : public ISdrDevice
{
public:
	virtual const RtlSdrTuner& Tuner() const = 0;

	// After a pause, the device needs an extra call. All the others make it themselves, but then they take longer.
	virtual void WakeUp() = 0;
	virtual SdrResult SetFrequency(uint32_t hz) = 0;
	virtual SdrResult SetSampleRate(uint32_t hz) = 0; // only while it doesn't receive
	// Past the tuner, with the automatic gain of the converter. Only while it doesn't receive. The tuner forgets its gain
	// and its filter when it is needed again.
	virtual SdrResult SetDirectSampling(bool isOn) = 0;
	virtual SdrResult SetFilter(uint32_t hz) = 0; // see RtlSdrFilterRequest(). Tunes again.
	virtual SdrResult SetGain(int tenthsOfDb) = 0;
	virtual SdrResult SetBiasTee(bool isOn) = 0; // stays on until it is switched off, also after closing

	virtual SdrResult Start(IRtlSdrReceiver& receiver) = 0;
};

// What ImSDR needs of librtlsdr
class IRtlSdrLibrary : public ISdrLibrary
{
public:
	virtual std::expected<std::unique_ptr<IRtlSdrDevice>, std::string> Open(const std::string& serialNumber) = 0;
};

} // namespace modules
