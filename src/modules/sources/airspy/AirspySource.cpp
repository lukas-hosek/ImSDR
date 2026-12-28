// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/airspy/AirspySource.hpp"

#include "modules/sources/airspy/AirspySettingsJson.hpp"
#include "modules/sources/sdr/SdrSource.inl"

#include <format>

namespace modules
{

template class SdrSource<AirspyTypes>;

void AirspySource::KeepLocked(AirspySettings& next, const AirspySettings& last) const
{
	next.filterWidth = last.filterWidth;
}

dsp::StreamInfo AirspySource::RawStreamInfo() const
{
	return {
		.format = dsp::SampleFormat::Ci16,
		.sampleRate = Settings().sampleRate,
		.maxBlockSamples = kAirspyTransferSamples,
		.effectiveBits = EffectiveBits(dsp::SampleFormat::Ci16),
	};
}

std::string AirspySource::DescribeSettings(IqStreamKind) const
{
	const AirspySettings& settings = Settings();
	const std::string others = std::format("{}{}", settings.biasTee ? ", Bias-T" : "",
		settings.suppressesSpurs && CanSuppressAirspySpurs(settings.sampleRate) ? ", spurs suppressed" : "");
	if (settings.gainMode != AirspyGainMode::Manual)
		return std::format("{} gain {}{}", NameOf(settings.gainMode), settings.gainLevel, others);
	const auto describeStage = [](bool isAutomatic, int gain) { return isAutomatic ? "auto" : std::to_string(gain); };
	const AirspyGains& gains = settings.manualGains;
	return std::format("LNA {}, mixer {}, VGA {}{}", describeStage(settings.isLnaAutomatic, gains.lna),
		describeStage(settings.isMixerAutomatic, gains.mixer), gains.vga, others);
}

dsp::SignalLevel AirspySource::TakeAdcLevel()
{
	// The front-end only sees what the filter of the conversion has left
	const dsp::SignalLevel level = Session().TakeAdcLevel();
	return Pipeline().CanBeginRun() ? dsp::SignalLevel() : level;
}

} // namespace modules
