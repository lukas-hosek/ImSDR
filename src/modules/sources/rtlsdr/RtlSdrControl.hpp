// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/rtlsdr/IRtlSdrLibrary.hpp"
#include "modules/sources/sdr/SdrControl.hpp"

namespace modules
{

// The one thread that calls librtlsdr
class RtlSdrControl final : public SdrControl
{
public:
	explicit RtlSdrControl(std::unique_ptr<IRtlSdrLibrary> library, std::chrono::milliseconds scanPeriod = kScanPeriod)
		: SdrControl("rtlsdr control", std::move(library), scanPeriod)
	{
	}

	IRtlSdrLibrary& Library() { return static_cast<IRtlSdrLibrary&>(SdrControl::Library()); }
};

} // namespace modules
