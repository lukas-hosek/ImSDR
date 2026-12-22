// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/airspy/IAirspyLibrary.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace modules
{

// The real one: libairspy
class AirspyLibrary final : public IAirspyLibrary
{
public:
	std::vector<SdrListing> ListDevices() override;
	std::expected<std::unique_ptr<IAirspyDevice>, std::string> Open(const std::string& serialNumber) override;
};

// The version alone, "1.0.0-rc10-6", from what the firmware says: "AirSpy NOS v1.0.0-rc10-6-g4008185 2020-05-08"
std::string_view AirspyFirmwareVersion(std::string_view description);

// What the tuner's registers 10 and 11 need for a step of its filter
std::array<uint8_t, 2> AirspyFilterRegisters(int step);

} // namespace modules
