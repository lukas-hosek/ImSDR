// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/airspy/IAirspyLibrary.hpp"
#include "modules/sources/sdr/SdrControl.hpp"

namespace modules
{

// The one thread that calls libairspy
class AirspyControl final : public SdrControl
{
public:
	explicit AirspyControl(std::unique_ptr<IAirspyLibrary> library, std::chrono::milliseconds scanPeriod = kScanPeriod)
		: SdrControl("airspy control", std::move(library), scanPeriod)
	{
	}

	IAirspyLibrary& Library() { return static_cast<IAirspyLibrary&>(SdrControl::Library()); }
};

} // namespace modules
