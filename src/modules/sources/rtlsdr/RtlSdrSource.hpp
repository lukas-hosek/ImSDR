// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/rtlsdr/RtlSdrSession.hpp"
#include "modules/sources/sdr/SdrProvider.hpp"
#include "modules/sources/sdr/SdrSource.hpp"

#include <string>

namespace modules
{

// Receives with an RTL-SDR
class RtlSdrSource final : public SdrSource<RtlSdrTypes>
{
public:
	// The control has to outlive the source
	RtlSdrSource(RtlSdrControl& control, std::string serialNumber);

	SourceStatus GetStatus() const override;

protected:
	RtlSdrSettings Limit(const RtlSdrSettings& settings) const override { return LimitRtlSdrSettings(settings); }
	void KeepLocked(RtlSdrSettings& next, const RtlSdrSettings& last) const override;
	void OnSettingsChanged() override;
	dsp::StreamInfo RawStreamInfo() const override;
	base::FixedString<96> DescribeDevice() const override;
	std::string DescribeSettings(IqStreamKind stream) const override;

private:
	IqCorrections Corrections() const { return {.dcBlock = Settings().dcBlock}; }
};

extern template class SdrSource<RtlSdrTypes>; // in RtlSdrSource.cpp

using RtlSdrProvider = SdrProvider<RtlSdrSource, RtlSdrTypes>;

} // namespace modules
