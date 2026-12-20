// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/airspy/AirspySession.hpp"
#include "modules/sources/sdr/SdrProvider.hpp"
#include "modules/sources/sdr/SdrSource.hpp"

#include <string>

namespace modules
{

// Receives with an Airspy R2
class AirspySource final : public SdrSource<AirspyTypes>
{
public:
	// The control has to outlive the source
	AirspySource(AirspyControl& control, std::string serialNumber) : SdrSource(control, std::move(serialNumber)) {}

protected:
	AirspySettings Limit(const AirspySettings& settings) const override { return LimitAirspySettings(settings); }
	void KeepLocked(AirspySettings& next, const AirspySettings& last) const override;
	bool NeedsNewRun(const AirspySettings& next, const AirspySettings& last) const override;
	dsp::StreamInfo RawStreamInfo() const override;
	std::string DescribeSettings(IqStreamKind stream) const override;
	dsp::SignalLevel TakeAdcLevel() override;
};

extern template class SdrSource<AirspyTypes>; // in AirspySource.cpp

using AirspyProvider = SdrProvider<AirspySource, AirspyTypes>;

} // namespace modules
