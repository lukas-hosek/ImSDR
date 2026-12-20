// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfSource.hpp"

#include "modules/sources/sdr/SdrSource.inl"

#include <format>

namespace modules
{

template class SdrSource<HackRfTypes>;

HackRfSource::HackRfSource(HackRfControl& control, std::string serialNumber)
	: SdrSource(control, std::move(serialNumber))
{
	Pipeline().SetCorrections(Settings().corrections);
}

SourceStatus HackRfSource::GetStatus() const
{
	SourceStatus status = SdrSource::GetStatus();
	const HackRfLosses& losses = Report().losses;
	status.hardwareGaps = losses.gapCount;
	status.longestHardwareGap =
		losses.longestGapBytes / (dsp::BytesPerSample(dsp::SampleFormat::Ci8) * Settings().sampleRate);
	return status;
}

void HackRfSource::KeepLocked(HackRfSettings& next, const HackRfSettings& last) const
{
	next.filterWidth = last.filterWidth;
}

dsp::StreamInfo HackRfSource::RawStreamInfo() const
{
	return {
		.format = dsp::SampleFormat::Ci8,
		.sampleRate = Settings().sampleRate,
		.maxBlockSamples = kHackRfTransferSamples,
		.effectiveBits = EffectiveBits(dsp::SampleFormat::Ci8),
	};
}

std::string HackRfSource::DescribeSettings(IqStreamKind stream) const
{
	const HackRfSettings& settings = Settings();
	return std::format("LNA {} dB, VGA {} dB{}{}{}", settings.lnaGain, settings.vgaGain,
		settings.preamp ? ", Preamp" : "", settings.biasTee ? ", Bias-T" : "",
		settings.corrections.Describe(stream, settings.decimation));
}

} // namespace modules
