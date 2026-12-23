// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/sdr/ISdrLibrary.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace modules
{

// Takes the samples, on a thread that belongs to libairspy. Must return within a few milliseconds, and not call the
// device.
class IAirspyReceiver
{
public:
	virtual ~IAirspyReceiver() = default;

	// The samples of the device's only converter, at twice the rate of the span. So many were lost before them, because
	// earlier calls took too long.
	virtual void Receive(std::span<const int16_t> samples, uint64_t lostSamples) = 0;
	// The same, as they come from USB, with 12 bits each: for dsp::UnpackRealSamples()
	virtual void ReceivePacked(std::span<const std::byte> bytes, uint64_t lostSamples) = 0;
};

// An open Airspy R2, until it is destroyed
class IAirspyDevice : public ISdrDevice
{
public:
	virtual std::expected<std::string, std::string> ReadFirmwareVersion() = 0;
	virtual SdrResult SetSampleRate(uint32_t hz) = 0; // of the span. Only while it doesn't receive.
	virtual SdrResult SetFrequency(uint32_t hz) = 0;
	virtual SdrResult SetLnaGain(int step) = 0;
	virtual SdrResult SetMixerGain(int step) = 0;
	virtual SdrResult SetVgaGain(int step) = 0;
	// The tuner then sets the gain of this stage by itself, and forgets the one that was set
	virtual SdrResult SetLnaAutomatic(bool isOn) = 0;
	virtual SdrResult SetMixerAutomatic(bool isOn) = 0;
	virtual SdrResult SetBiasTee(bool isOn) = 0; // stays on until it is switched off, also after Stop()

	virtual SdrResult Start(IAirspyReceiver& receiver) = 0;
	// From 0, the narrowest. Only while it receives, as Start() brings back the filter of the firmware.
	virtual SdrResult SetFilter(int step) = 0;
};

// What ImSDR needs of libairspy
class IAirspyLibrary : public ISdrLibrary
{
public:
	virtual std::expected<std::unique_ptr<IAirspyDevice>, std::string> Open(const std::string& serialNumber) = 0;
};

} // namespace modules
