// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Converter.hpp"

#include <span>
#include <string>

namespace engine
{

struct ConverterPreset
{
	std::string name;
	dsp::Converter converter;
};

// Those that come with ImSDR. The first one is no converter at all.
std::span<const ConverterPreset> BuiltInConverters();

} // namespace engine
