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

using HackRfResult = SdrResult;
using HackRfListing = SdrListing;

// Since the device began to receive, including its unavoidable gap at the beginning. The device reports only how many
// gaps there were, not how long all of them were together.
struct HackRfLosses
{
	uint32_t gapCount = 0;
	uint32_t longestGapBytes = 0;
};

// Takes the samples, on a thread that belongs to libhackrf. Must return quickly, and not call the device.
class IHackRfReceiver
{
public:
	virtual ~IHackRfReceiver() = default;

	virtual void Receive(std::span<const std::byte> samples) = 0; // ci8
};

// An open HackRF, until it is destroyed. There is nothing here that transmits.
class IHackRfDevice : public ISdrDevice
{
public:
	virtual std::expected<std::string, std::string> ReadFirmwareVersion() = 0;
	virtual std::expected<bool, std::string> HasExternalClock() = 0; // then the device uses it by itself
	virtual std::expected<HackRfLosses, std::string> ReadLosses() = 0;

	virtual HackRfResult SetSampleRate(double hz) = 0; // changes the filter as well
	virtual HackRfResult SetFilterWidth(uint32_t hz) = 0;
	virtual HackRfResult SetFrequency(uint64_t hz) = 0;
	virtual HackRfResult SetLnaGain(int db) = 0;
	virtual HackRfResult SetVgaGain(int db) = 0;
	virtual HackRfResult SetPreamp(bool isOn) = 0;
	virtual HackRfResult SetBiasTee(bool isOn) = 0; // always off again after Stop()

	virtual HackRfResult Start(IHackRfReceiver& receiver) = 0;
};

// What ImSDR needs of libhackrf
class IHackRfLibrary : public ISdrLibrary
{
public:
	virtual std::expected<std::unique_ptr<IHackRfDevice>, std::string> Open(const std::string& serialNumber) = 0;
};

} // namespace modules
