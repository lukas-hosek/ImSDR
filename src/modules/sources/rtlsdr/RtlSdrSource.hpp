// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/rtlsdr/RtlSdrSession.hpp"
#include "modules/sources/sdr/SdrProvider.hpp"
#include "modules/sources/sdr/SdrSource.hpp"

#include <optional>
#include <string>

namespace modules
{

// Receives with an RTL-SDR
class RtlSdrSource final : public SdrSource<RtlSdrTypes>
{
public:
	// The control has to outlive the source
	RtlSdrSource(RtlSdrControl& control, std::string serialNumber);

	// On HF: the tuner isn't used, so its gain and its filter do nothing
	bool IsDirectSampling() const { return IsDirectSamplingAt(TunerFrequency()); }
	// The part of HF that shows up mirrored where the source receives now, as strong as at its own place
	std::optional<FrequencyRange> MirroredRange() const;

	SourceStatus GetStatus() const override;

protected:
	RtlSdrSettings Limit(const RtlSdrSettings& settings) const override { return LimitRtlSdrSettings(settings); }
	void KeepLocked(RtlSdrSettings& next, const RtlSdrSettings& last) const override;
	bool NeedsNewRun(double oldTunerHz, double newTunerHz) const override;
	void OnSettingsChanged() override;
	dsp::StreamInfo RawStreamInfo() const override;
	base::FixedString<96> DescribeDevice() const override;
	std::string DescribeSettings(IqStreamKind stream) const override;

private:
	bool IsDirectSamplingAt(double tunerHz) const
	{
		return tunerHz < kRtlSdrLowestTunerFrequency && !Report().hasUpconverter;
	}
	IqCorrections Corrections() const { return {.dcBlock = Settings().dcBlock}; }
};

extern template class SdrSource<RtlSdrTypes>; // in RtlSdrSource.cpp

using RtlSdrProvider = SdrProvider<RtlSdrSource, RtlSdrTypes>;

} // namespace modules
