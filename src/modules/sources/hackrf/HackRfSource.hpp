// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/hackrf/HackRfSession.hpp"
#include "modules/sources/sdr/SdrProvider.hpp"
#include "modules/sources/sdr/SdrSource.hpp"

#include <string>

namespace modules
{

// Receives with a HackRF
class HackRfSource final : public SdrSource<HackRfTypes>
{
public:
	// The control has to outlive the source
	HackRfSource(HackRfControl& control, std::string serialNumber);

	SourceStatus GetStatus() const override;

protected:
	HackRfSettings Limit(const HackRfSettings& settings) const override { return LimitHackRfSettings(settings); }
	void KeepLocked(HackRfSettings& next, const HackRfSettings& last) const override;
	void OnSettingsChanged() override { Pipeline().SetCorrections(Settings().corrections); }
	dsp::StreamInfo RawStreamInfo() const override;
	std::string DescribeSettings(IqStreamKind stream) const override;
};

extern template class SdrSource<HackRfTypes>; // in HackRfSource.cpp

using HackRfProvider = SdrProvider<HackRfSource, HackRfTypes>;

} // namespace modules
