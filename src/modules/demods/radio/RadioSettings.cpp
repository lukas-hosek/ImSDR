// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioSettings.hpp"

#include "dsp/ToneSquelch.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace modules
{

// Hz. SSB's filter begins above 0, the others are the same on both sides.
constexpr std::array<double, 3> kWfmFilterWidths = {150'000, 200'000, 250'000};
constexpr std::array<double, 4> kNfmFilterWidths = {8'000, 12'500, 16'000, 25'000};
constexpr std::array<double, 3> kAmFilterWidths = {6'000, 9'000, 12'000};
constexpr std::array<double, 4> kSsbFilterWidths = {1'800, 2'400, 2'700, 3'000};
constexpr std::array<double, 4> kCwFilterWidths = {100, 250, 500, 1'000};
constexpr double kSsbLowEdge = 300;

// What the filters allow
struct EdgeLimits
{
	double lowestLow = 0; // of the low edge, in SSB
	double highestLow = 0;
	double narrowest = 0;
	double highestHigh = 0;
};

static EdgeLimits GetEdgeLimits(RadioMode mode)
{
	switch (mode)
	{
	case RadioMode::Nfm:
		return {.narrowest = 3'000, .highestHigh = 15'000};
	case RadioMode::Am:
		return {.narrowest = 2'000, .highestHigh = 15'000};
	case RadioMode::Usb:
	case RadioMode::Lsb:
		return {.lowestLow = 0, .highestLow = 1'000, .narrowest = 200, .highestHigh = 6'000};
	case RadioMode::Cw:
		return {.narrowest = 50, .highestHigh = 1'500};
	case RadioMode::Wfm:
		break;
	}
	return {};
}

static bool IsSideband(RadioMode mode) { return mode == RadioMode::Usb || mode == RadioMode::Lsb; }

const char* ModeName(RadioMode mode)
{
	switch (mode)
	{
	case RadioMode::Wfm:
		return "WFM";
	case RadioMode::Nfm:
		return "NFM";
	case RadioMode::Am:
		return "AM";
	case RadioMode::Usb:
		return "USB";
	case RadioMode::Lsb:
		return "LSB";
	case RadioMode::Cw:
		return "CW";
	}
	return "";
}

ModeSettings& CurrentModeSettings(RadioSettings& settings)
{
	switch (settings.mode)
	{
	case RadioMode::Wfm:
		break;
	case RadioMode::Nfm:
		return settings.nfm.common;
	case RadioMode::Am:
		return settings.am.common;
	case RadioMode::Usb:
	case RadioMode::Lsb:
		return settings.ssb.common;
	case RadioMode::Cw:
		return settings.cw.common;
	}
	return settings.wfm.common;
}

const ModeSettings& CurrentModeSettings(const RadioSettings& settings)
{
	return CurrentModeSettings(const_cast<RadioSettings&>(settings));
}

void ResetCurrentMode(RadioSettings& settings)
{
	const RadioSettings defaults;
	switch (settings.mode)
	{
	case RadioMode::Wfm:
		settings.wfm = defaults.wfm;
		break;
	case RadioMode::Nfm:
		settings.nfm = defaults.nfm;
		break;
	case RadioMode::Am:
		settings.am = defaults.am;
		break;
	case RadioMode::Usb:
	case RadioMode::Lsb:
		settings.ssb = defaults.ssb;
		break;
	case RadioMode::Cw:
		settings.cw = defaults.cw;
		break;
	}
}

AgcSettings* CurrentAgc(RadioSettings& settings)
{
	switch (settings.mode)
	{
	case RadioMode::Wfm:
	case RadioMode::Nfm:
		break;
	case RadioMode::Am:
		return &settings.am.agc;
	case RadioMode::Usb:
	case RadioMode::Lsb:
		return &settings.ssb.agc;
	case RadioMode::Cw:
		return &settings.cw.agc;
	}
	return nullptr;
}

const AgcSettings* CurrentAgc(const RadioSettings& settings)
{
	return CurrentAgc(const_cast<RadioSettings&>(settings));
}

bool HasAgcHang(RadioMode mode) { return mode != RadioMode::Am; }

const AgcPresets& GetAgcPresets(RadioMode mode)
{
	assert(mode != RadioMode::Wfm && mode != RadioMode::Nfm);
	if (mode == RadioMode::Am)
		return kAmAgcPresets;
	return mode == RadioMode::Cw ? kCwAgcPresets : kSsbAgcPresets;
}

std::optional<AgcSpeed> AgcSpeedOf(RadioMode mode, const AgcSettings& agc)
{
	if (!agc.isOn)
		return AgcSpeed::Off;
	const AgcPresets& presets = GetAgcPresets(mode);
	const auto isPreset = [&](const AgcPreset& preset) { return agc.hang == preset.hang && agc.decay == preset.decay; };
	if (isPreset(presets.slow))
		return AgcSpeed::Slow;
	if (isPreset(presets.fast))
		return AgcSpeed::Fast;
	return std::nullopt;
}

void SetAgcSpeed(RadioMode mode, AgcSettings& agc, AgcSpeed speed)
{
	agc.isOn = speed != AgcSpeed::Off;
	if (!agc.isOn)
		return;
	const AgcPresets& presets = GetAgcPresets(mode);
	const AgcPreset& preset = speed == AgcSpeed::Slow ? presets.slow : presets.fast;
	agc.hang = preset.hang;
	agc.decay = preset.decay;
}

FilterEdges GetFilterEdges(const RadioSettings& settings)
{
	const ModeSettings& mode = CurrentModeSettings(settings);
	if (settings.mode == RadioMode::Lsb)
		return {-mode.highEdge, -mode.lowEdge};
	return {mode.lowEdge, mode.highEdge};
}

std::span<const double> FilterWidths(RadioMode mode)
{
	switch (mode)
	{
	case RadioMode::Wfm:
		return kWfmFilterWidths;
	case RadioMode::Nfm:
		return kNfmFilterWidths;
	case RadioMode::Am:
		return kAmFilterWidths;
	case RadioMode::Usb:
	case RadioMode::Lsb:
		return kSsbFilterWidths;
	case RadioMode::Cw:
		return kCwFilterWidths;
	}
	return {};
}

FilterEdges FilterPreset(RadioMode mode, double width)
{
	if (IsSideband(mode))
		return {kSsbLowEdge, kSsbLowEdge + width};
	return {-width / 2, width / 2};
}

void SetFilterWidth(RadioSettings& settings, double width)
{
	const FilterEdges preset = FilterPreset(settings.mode, width);
	ModeSettings& mode = CurrentModeSettings(settings);
	mode.lowEdge = preset.low;
	mode.highEdge = preset.high;
}

bool CanSetBandEdges(RadioMode mode) { return mode != RadioMode::Wfm; }

static double FindNearest(std::span<const double> values, double wanted)
{
	return *std::ranges::min_element(values, {}, [wanted](double value) { return std::abs(value - wanted); });
}

// A value that isn't a number gets the default
static double LimitNumber(double value, double lowest, double highest, double fallback)
{
	return std::isfinite(value) ? std::clamp(value, lowest, highest) : fallback;
}

static void LimitEdges(RadioMode mode, ModeSettings& settings, const ModeSettings& defaults)
{
	if (mode == RadioMode::Wfm)
	{
		const double width = FindNearest(kWfmFilterWidths, settings.highEdge - settings.lowEdge);
		settings.lowEdge = -width / 2;
		settings.highEdge = width / 2;
		return;
	}
	const EdgeLimits limits = GetEdgeLimits(mode);
	if (IsSideband(mode))
	{
		settings.lowEdge = LimitNumber(settings.lowEdge, limits.lowestLow, limits.highestLow, defaults.lowEdge);
		settings.highEdge = LimitNumber(
			settings.highEdge, settings.lowEdge + limits.narrowest, limits.highestHigh, defaults.highEdge);
		return;
	}
	settings.highEdge = LimitNumber(settings.highEdge, limits.narrowest / 2, limits.highestHigh, defaults.highEdge);
	settings.lowEdge = -settings.highEdge;
}

void SetBandEdge(RadioSettings& settings, BandEdge edge, double offset)
{
	if (!CanSetBandEdges(settings.mode) || !std::isfinite(offset))
		return;
	ModeSettings& mode = CurrentModeSettings(settings);
	offset = std::round(offset);
	if (IsSideband(settings.mode))
	{
		// LSB keeps the edges of USB, mirrored
		const bool isUsbLowEdge = (edge == BandEdge::Low) == (settings.mode == RadioMode::Usb);
		if (settings.mode == RadioMode::Lsb)
			offset = -offset;
		// The other edge stays where it is
		if (isUsbLowEdge)
			mode.lowEdge = std::min(offset, mode.highEdge - GetEdgeLimits(settings.mode).narrowest);
		else
			mode.highEdge = offset;
	}
	else
		mode.highEdge = std::abs(offset); // the limits mirror it to the low edge
	LimitEdges(settings.mode, mode, ModeSettings());
}

static void LimitModeSettings(RadioMode mode, ModeSettings& settings, const ModeSettings& defaults)
{
	LimitEdges(mode, settings, defaults);
	settings.snapHz = std::isfinite(settings.snapHz) ? FindNearest(kSnapSteps, settings.snapHz) : defaults.snapHz;
	// In whole dB, as the slider sets it
	if (settings.squelch && !std::isfinite(*settings.squelch))
		settings.squelch.reset();
	else if (settings.squelch)
		settings.squelch = std::round(std::clamp(*settings.squelch, kLowestSquelch, kHighestSquelch));
}

// In AM the hang is always 0
static void LimitAgc(AgcSettings& agc, const AgcSettings& defaults, bool hasHang)
{
	if (!hasHang)
		agc.hang = 0;
	else
		agc.hang = std::isfinite(agc.hang) ? FindNearest(kAgcHangs, agc.hang) : defaults.hang;
	agc.decay = std::isfinite(agc.decay) ? FindNearest(kAgcDecays, agc.decay) : defaults.decay;
	// In whole dB, as the sliders set them
	agc.maxGain = static_cast<float>(
		std::round(LimitNumber(agc.maxGain, kLowestAgcMaxGain, kHighestAgcGain, defaults.maxGain)));
	agc.fixedGain = static_cast<float>(std::round(LimitNumber(agc.fixedGain, 0, kHighestAgcGain, defaults.fixedGain)));
}

RadioSettings LimitRadioSettings(RadioSettings settings)
{
	const RadioSettings defaults;
	LimitModeSettings(RadioMode::Wfm, settings.wfm.common, defaults.wfm.common);
	LimitModeSettings(RadioMode::Nfm, settings.nfm.common, defaults.nfm.common);
	LimitModeSettings(RadioMode::Am, settings.am.common, defaults.am.common);
	LimitModeSettings(RadioMode::Usb, settings.ssb.common, defaults.ssb.common);
	LimitModeSettings(RadioMode::Cw, settings.cw.common, defaults.cw.common);
	settings.wfm.deEmphasis = FindNearest(kWfmDeEmphases, settings.wfm.deEmphasis);
	settings.cw.pitch = FindNearest(kCwPitches, settings.cw.pitch);
	LimitAgc(settings.am.agc, defaults.am.agc, HasAgcHang(RadioMode::Am));
	LimitAgc(settings.ssb.agc, defaults.ssb.agc, HasAgcHang(RadioMode::Usb));
	LimitAgc(settings.cw.agc, defaults.cw.agc, HasAgcHang(RadioMode::Cw));
	std::optional<double>& tone = settings.nfm.toneSquelch;
	tone = tone && std::isfinite(*tone) ? std::optional(FindNearest(dsp::kCtcssTones, *tone)) : std::nullopt;
	settings.volume = static_cast<float>(LimitNumber(settings.volume, 0, 1, defaults.volume));
	return settings;
}

} // namespace modules
