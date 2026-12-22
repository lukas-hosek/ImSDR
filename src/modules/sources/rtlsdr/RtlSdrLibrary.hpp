// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/rtlsdr/IRtlSdrLibrary.hpp"

#include <string_view>

namespace modules
{

// The real one: librtlsdr
class RtlSdrLibrary final : public IRtlSdrLibrary
{
public:
	std::vector<SdrListing> ListDevices() override;
	std::expected<std::unique_ptr<IRtlSdrDevice>, std::string> Open(const std::string& serialNumber) override;
};

// Most sticks leave the factory with the same serial number. The second one becomes "00000001 #2".
std::vector<std::string> DistinctRtlSdrSerialNumbers(std::vector<std::string> serialNumbers);

// By the name of its chip and the device's USB strings, or why ImSDR can't use it: other tuners have other gains,
// filters and frequencies
std::expected<RtlSdrTuner, std::string> IdentifyRtlSdrTuner(
	std::string_view chip, std::string_view manufacturer, std::string_view product);

} // namespace modules
