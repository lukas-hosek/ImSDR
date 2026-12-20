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
	next.usbPacking = last.usbPacking;
}

bool AirspySource::NeedsNewRun(const AirspySettings& next, const AirspySettings& last) const
{
	return next.usbPacking != last.usbPacking;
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
	const char* const biasTee = settings.biasTee ? ", Bias-T" : "";
	if (settings.gainMode != AirspyGainMode::Manual)
		return std::format("{} gain {}{}", NameOf(settings.gainMode), settings.gainLevel, biasTee);
	const auto describeStage = [](bool isAutomatic, int gain) { return isAutomatic ? "auto" : std::to_string(gain); };
	const AirspyGains& gains = settings.manualGains;
	return std::format("LNA {}, mixer {}, VGA {}{}", describeStage(settings.isLnaAutomatic, gains.lna),
		describeStage(settings.isMixerAutomatic, gains.mixer), gains.vga, biasTee);
}

dsp::SignalLevel AirspySource::TakeAdcLevel()
{
	// The front-end only sees what the filter of the conversion has left
	const dsp::SignalLevel level = Session().TakeAdcLevel();
	return Pipeline().CanBeginRun() ? dsp::SignalLevel() : level;
}

} // namespace modules
