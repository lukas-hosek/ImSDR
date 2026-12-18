// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/SettingsJson.hpp"
#include "modules/demods/radio/RadioSettings.hpp"

// The names of the radio's enums in its JSON. Only for .cpp files: Glaze compiles slowly.

template <>
struct glz::meta<modules::RadioMode>
{
	using enum modules::RadioMode;
	static constexpr auto value = glz::enumerate(Wfm, Nfm, Am, Usb, Lsb, Cw);
};

template <>
struct glz::meta<modules::AgcSpeed>
{
	using enum modules::AgcSpeed;
	static constexpr auto value = glz::enumerate(Off, Slow, Fast);
};

template <>
struct glz::meta<modules::AmDetector>
{
	using enum modules::AmDetector;
	static constexpr auto value = glz::enumerate(Envelope, Sync);
};

template <>
struct glz::meta<modules::NoiseReduction>
{
	using enum modules::NoiseReduction;
	static constexpr auto value = glz::enumerate(Off, Low, High);
};
