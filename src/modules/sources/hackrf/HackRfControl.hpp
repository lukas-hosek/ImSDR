// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/hackrf/IHackRfLibrary.hpp"
#include "modules/sources/sdr/SdrControl.hpp"

namespace modules
{

// The one thread that calls libhackrf
class HackRfControl final : public SdrControl
{
public:
	explicit HackRfControl(std::unique_ptr<IHackRfLibrary> library, std::chrono::milliseconds scanPeriod = kScanPeriod)
		: SdrControl("hackrf control", std::move(library), scanPeriod)
	{
	}

	IHackRfLibrary& Library() { return static_cast<IHackRfLibrary&>(SdrControl::Library()); }
};

} // namespace modules
