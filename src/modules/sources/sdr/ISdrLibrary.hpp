// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <expected>
#include <string>
#include <vector>

namespace modules
{

// Nothing, or why it failed
using SdrResult = std::expected<void, std::string>;

// An SDR that is plugged in
struct SdrListing
{
	std::string serialNumber;
	std::string name; // "HackRF One"

	bool operator==(const SdrListing&) const = default;
};

// What every open SDR can do. Each kind has an interface of its own that adds its settings and Start(). The calls block
// until the device has answered, so they are only for the control thread.
class ISdrDevice
{
public:
	virtual ~ISdrDevice() = default;

	virtual std::expected<std::string, std::string> ReadFirmwareVersion() = 0;
	virtual void Stop() = 0; // no samples arrive any more once it returns
	virtual bool IsStreaming() = 0; // false if it has failed or was unplugged
};

// What ImSDR needs of the library for one kind of SDR. Each kind has an interface of its own that adds Open(), so that
// tests can put a fake device in its place. Used by one thread at a time.
class ISdrLibrary
{
public:
	virtual ~ISdrLibrary() = default;

	virtual std::vector<SdrListing> ListDevices() = 0;
};

} // namespace modules
