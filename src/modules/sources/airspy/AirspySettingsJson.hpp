// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/SettingsJson.hpp"
#include "modules/sources/airspy/AirspySettings.hpp"

// The names of the gain modes in the JSON. Only for .cpp files: Glaze compiles slowly.

template <>
struct glz::meta<modules::AirspyGainMode>
{
	using enum modules::AirspyGainMode;
	static constexpr auto value = glz::enumerate(Sensitive, Linear, Manual);
};
