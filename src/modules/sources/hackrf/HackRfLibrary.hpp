// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/hackrf/IHackRfLibrary.hpp"

namespace modules
{

// The real one: libhackrf
class HackRfLibrary final : public IHackRfLibrary
{
public:
	HackRfLibrary();
	~HackRfLibrary() override;
	HackRfLibrary(const HackRfLibrary&) = delete;
	HackRfLibrary& operator=(const HackRfLibrary&) = delete;

	std::vector<HackRfListing> ListDevices() override;
	std::expected<std::unique_ptr<IHackRfDevice>, std::string> Open(const std::string& serialNumber) override;

private:
	bool _isReady = false; // without USB there are just no devices
};

} // namespace modules
