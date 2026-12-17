// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace modules
{

// Nothing, or why it failed
using HackRfResult = std::expected<void, std::string>;

// A HackRF that is plugged in
struct HackRfListing
{
	std::string serialNumber;
	std::string name; // "HackRF One"

	bool operator==(const HackRfListing&) const = default;
};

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

// An open HackRF, until it is destroyed. The calls block until the device has answered, so they are only for the
// control thread. There is nothing here that transmits.
class IHackRfDevice
{
public:
	virtual ~IHackRfDevice() = default;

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
	virtual void Stop() = 0; // the receiver isn't called any more once it returns
	virtual bool IsStreaming() = 0; // false if it has failed or was unplugged
};

// What ImSDR needs of libhackrf, so that tests can put a fake device in its place. Used by one thread at a time.
class IHackRfLibrary
{
public:
	virtual ~IHackRfLibrary() = default;

	virtual std::vector<HackRfListing> ListDevices() = 0;
	virtual std::expected<std::unique_ptr<IHackRfDevice>, std::string> Open(const std::string& serialNumber) = 0;
};

} // namespace modules
