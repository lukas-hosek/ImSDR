// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrSource.hpp"

#include "modules/sources/sdr/SdrSource.inl"

#include <format>

namespace modules
{

template class SdrSource<RtlSdrTypes>;

RtlSdrSource::RtlSdrSource(RtlSdrControl& control, std::string serialNumber)
	: SdrSource(control, std::move(serialNumber))
{
	Pipeline().SetCorrections(Corrections());
}

SourceStatus RtlSdrSource::GetStatus() const
{
	SourceStatus status = SdrSource::GetStatus();
	status.hardwareGaps = Session().LossCount();
	status.longestHardwareGap = Session().LongestLoss();
	return status;
}

void RtlSdrSource::KeepLocked(RtlSdrSettings& next, const RtlSdrSettings& last) const
{
	next.filterWidth = last.filterWidth;
}

void RtlSdrSource::OnSettingsChanged()
{
	Pipeline().SetCorrections(Corrections());
}

dsp::StreamInfo RtlSdrSource::RawStreamInfo() const
{
	return {
		.format = dsp::SampleFormat::Cu8,
		.sampleRate = Settings().sampleRate,
		.maxBlockSamples = kRtlSdrTransferSamples,
		.effectiveBits = EffectiveBits(dsp::SampleFormat::Cu8),
	};
}

base::FixedString<96> RtlSdrSource::DescribeDevice() const
{
	const std::string_view tuner = Report().tuner.View();
	return tuner.empty() ? SdrSource::DescribeDevice() :
		base::FixedString<96>::Format("{} · {} tuner", RtlSdrTypes::kName, tuner);
}

std::string RtlSdrSource::DescribeSettings(IqStreamKind stream) const
{
	const RtlSdrSettings& settings = Settings();
	return std::format("Gain {:.1f} dB{}{}", settings.gain / 10.0, settings.biasTee ? ", Bias-T" : "",
		Corrections().Describe(stream, settings.decimation));
}

} // namespace modules
